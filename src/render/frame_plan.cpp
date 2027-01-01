#include "render/frame_plan.hpp"

#include "content/lighting_state.hpp"
#include "scene/lot_snow.hpp"
#include "scene/sim_shadows.hpp"
#include "scene/view.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <functional>
#include <iterator>
#include <limits>
#include <numbers>
#include <optional>

namespace ts2::render {

namespace {

// A Sim's lights outdoors: the lighting with its Sim-only lights merged in. A Sim's parts and the
// Sims beside it are drawn with the same lighting, so the last merge is kept and reused while its
// source is the same. Each drawing thread keeps its own.
const scene::ObjectLighting& simLightingFor(const scene::ObjectLighting& lighting) {
    thread_local scene::ObjectLighting source, merged;
    thread_local bool made = false;
    if (!made || !(lighting == source)) {
        source = lighting;
        merged = scene::withSimLights(lighting);
        made = true;
    }
    return merged;
}

struct CameraAxes {
    Vec3 right, up, forward;
};

// The camera's right, up and forward in the world. Looking straight down or up, the world's y
// stands in for up so right stays defined.
CameraAxes cameraAxes(const Camera& camera) {
    const Vec3 forward = normalize(sub(camera.target, camera.eye));
    const Vec3 side = cross(forward, {0, 0, 1});
    const Vec3 right = normalize(dot(side, side) > 1e-8f ? side : cross(forward, {0, 1, 0}));
    return {right, cross(right, forward), forward};
}

} // namespace

namespace {

// A box in clip space: its low corner, and its three edges from there, each either not walked or
// walked. Every object takes this each frame, so it skips the arrays' bounds checks.
struct ClipBox {
    float base[4];
    float edge[3][2][4] = {};

    ClipBox(const Mat4& clip, const std::array<float, 3>& low, const std::array<float, 3>& high) {
        const float* const rows = clip.m.data();
        const float lx = low.data()[0], ly = low.data()[1], lz = low.data()[2];
        const float sizes[3] = {high.data()[0] - lx, high.data()[1] - ly, high.data()[2] - lz};
        for (int r = 0; r < 4; ++r) {
            const float* row = rows + r * 4;
            base[r] = row[0] * lx + row[1] * ly + row[2] * lz + row[3];
            for (int k = 0; k < 3; ++k) {
                edge[k][1][r] = row[k] * sizes[k];
            }
        }
    }

    // One bit for each side of the clip volume corner `c` is outside of.
    unsigned sidesOutside(int c) const {
        const float(&x)[4] = edge[0][c & 1];
        const float(&y)[4] = edge[1][(c >> 1) & 1];
        const float(&z)[4] = edge[2][(c >> 2) & 1];
        float p[4];
        for (int r = 0; r < 4; ++r) {
            p[r] = base[r] + x[r] + y[r] + z[r];
        }
        return unsigned{p[0] < -p[3]} | unsigned{p[0] > p[3]} << 1 | unsigned{p[1] < -p[3]} << 2 | unsigned{p[1] > p[3]} << 3 |
               unsigned{p[2] < 0} << 4 | unsigned{p[2] > p[3]} << 5;
    }
};

} // namespace

InView boxInView(const Mat4& clip, const std::array<float, 3>& low, const std::array<float, 3>& high) {
    const ClipBox box(clip, low, high);
    unsigned onAll = 63, onAny = 0;
    for (int c = 0; c < 8; ++c) {
        const unsigned sides = box.sidesOutside(c);
        onAll &= sides;
        onAny |= sides;
        if (onAll == 0 && onAny != 0) {
            return InView::Partly;
        }
    }
    return onAll != 0 ? InView::Outside : InView::Inside;
}

bool boxOutside(const Mat4& clip, const std::array<float, 3>& low, const std::array<float, 3>& high) {
    const ClipBox box(clip, low, high);
    unsigned onAll = 63;
    for (int c = 0; c < 8 && onAll != 0; ++c) {
        onAll &= box.sidesOutside(c);
    }
    return onAll != 0;
}

float nearestDepth(const Mat4& clip, const std::array<float, 3>& low, const std::array<float, 3>& high, float nearZ) {
    float nearest = std::numeric_limits<float>::max();
    for (int c = 0; c < 8; ++c) {
        const float x = c & 1 ? high[0] : low[0], y = c & 2 ? high[1] : low[1], z = c & 4 ? high[2] : low[2];
        const float w = clip.m[12] * x + clip.m[13] * y + clip.m[14] * z + clip.m[15];
        nearest = std::min(nearest, w > 1e-5f ? w : nearZ);
    }
    return nearest;
}

FrameView FrameView::make(const Camera& camera, unsigned width, unsigned height) {
    FrameView f;
    f.camera = &camera;
    f.aspect = height ? static_cast<float>(width) / static_cast<float>(height) : 1.0f;
    f.height = static_cast<float>(height);
    f.fovY = camera.fovX > 0 ? 2 * std::atan(std::tan(camera.fovX / 2) / f.aspect) : camera.fovY;
    f.nearZ = camera.nearPlane > 0 ? camera.nearPlane : camera.farPlane / 10000;
    const auto& box = camera.orthographic;
    Mat4 projection = box[1] > box[0] ? Mat4::orthographic(box[0], box[1], box[2], box[3], f.nearZ, camera.farPlane)
                                      : Mat4::perspective(f.fovY, f.aspect, f.nearZ, camera.farPlane);
    for (int i = 0; i < 4; ++i) {
        projection.m[i] += camera.shiftX * projection.m[12 + i];
        projection.m[4 + i] += camera.shiftY * projection.m[12 + i];
    }
    f.viewProjection = projection * Mat4::lookAt(camera.eye, camera.target, camera.up);
    f.sun = normalize({0.4f, -0.5f, 0.75f});
    return f;
}

Mat4 poolMirror(const Mat4& viewProjection, float plane, float keepBelow) {
    return planeMirror(viewProjection, {0, 0, 1, -plane}, keepBelow);
}

Mat4 planeMirror(const Mat4& viewProjection, const std::array<float, 4>& plane, float keepBehind) {
    // A point p goes to p - 2 (dot(n, p) + d) n.
    Mat4 mirror;
    for (std::size_t i = 0; i < 3; ++i) {
        for (std::size_t j = 0; j < 3; ++j) {
            mirror.m[i * 4 + j] = (i == j ? 1.0f : 0.0f) - 2 * plane[i] * plane[j];
        }
        mirror.m[i * 4 + 3] = -2 * plane[3] * plane[i];
    }
    Mat4 r = viewProjection * mirror;
    for (int c = 0; c < 4; ++c) {
        r.m[c] = -r.m[c];
    }
    const std::array<float, 4> front{plane[0], plane[1], plane[2], plane[3] + keepBehind};
    for (int c = 0; c < 4; ++c) {
        r.m[8 + c] = r.m[12 + c] - front[c];
    }
    return r;
}

scene::Transform FramePlan::glassPlace(const RendererState& s, const Draw& d) {
    const int joint = d.primitive->glassJoint;
    const auto i = static_cast<std::size_t>(d.instance - s.instances_.data());
    if (joint < 0 || i >= s.jointBase_.size() || s.jointBase_[i] < 0 || joint >= s.jointCount_[i]) {
        return d.instance->transform;
    }
    const std::size_t start = (static_cast<std::size_t>(s.jointBase_[i]) + static_cast<std::size_t>(joint)) * 12;
    if (start + 12 > s.jointData_.size()) {
        return d.instance->transform;
    }
    scene::Transform posed;
    std::copy_n(s.jointData_.begin() + static_cast<std::ptrdiff_t>(start), 12, posed.m.begin());
    return d.instance->transform * posed;
}

MirrorUniforms FramePlan::mirrorUniformsFor(const FrameView& f, const scene::Transform& place) {
    MirrorUniforms u{};
    std::copy(f.viewProjection.m.begin(), f.viewProjection.m.end(), u.viewProjection);
    const auto& t = place.m;
    const float model[16] = {t[0], t[1], t[2], t[3], t[4], t[5], t[6], t[7], t[8], t[9], t[10], t[11], 0, 0, 0, 1};
    std::copy(std::begin(model), std::end(model), u.model);
    return u;
}

std::optional<MirrorGlass> mirrorGlass(const FrameView& f, const Draw& d, const scene::Transform& place, unsigned width, unsigned height) {
    const GpuPrimitive& p = *d.primitive;
    if (!p.mirror || !p.hasBox || width == 0 || height == 0 || !d.material || !d.material->mirror) {
        return std::nullopt;
    }
    // The plane goes to world space by the placement's inverse transpose: its cofactors, signed by its
    // determinant.
    const auto& t = place.m;
    const auto a = [&](std::size_t r, std::size_t c) { return t[r * 4 + c]; };
    const std::array<float, 9> cof{a(1, 1) * a(2, 2) - a(1, 2) * a(2, 1), a(1, 2) * a(2, 0) - a(1, 0) * a(2, 2), a(1, 0) * a(2, 1) - a(1, 1) * a(2, 0),
                                   a(0, 2) * a(2, 1) - a(0, 1) * a(2, 2), a(0, 0) * a(2, 2) - a(0, 2) * a(2, 0), a(0, 1) * a(2, 0) - a(0, 0) * a(2, 1),
                                   a(0, 1) * a(1, 2) - a(0, 2) * a(1, 1), a(0, 2) * a(1, 0) - a(0, 0) * a(1, 2), a(0, 0) * a(1, 1) - a(0, 1) * a(1, 0)};
    const float det = a(0, 0) * cof[0] + a(0, 1) * cof[1] + a(0, 2) * cof[2];
    if (!(std::abs(det) > 1e-12f)) {
        return std::nullopt;
    }
    const Vec3 local{p.plane[0], p.plane[1], p.plane[2]};
    Vec3 normal{};
    for (std::size_t r = 0; r < 3; ++r) {
        normal[r] = (det < 0 ? -1.0f : 1.0f) * (cof[r * 3] * local[0] + cof[r * 3 + 1] * local[1] + cof[r * 3 + 2] * local[2]);
    }
    if (!(dot(normal, normal) > 1e-12f)) {
        return std::nullopt;
    }
    normal = normalize(normal);
    const Vec3 on = scale(local, -p.plane[3]);
    const Vec3 at{a(0, 0) * on[0] + a(0, 1) * on[1] + a(0, 2) * on[2] + a(0, 3), a(1, 0) * on[0] + a(1, 1) * on[1] + a(1, 2) * on[2] + a(1, 3),
                  a(2, 0) * on[0] + a(2, 1) * on[1] + a(2, 2) * on[2] + a(2, 3)};
    const std::array<float, 4> plane{normal[0], normal[1], normal[2], -dot(normal, at)};
    const Camera& camera = *f.camera;
    const bool square = camera.orthographic[1] != camera.orthographic[0];
    const float front = square ? -dot(normal, sub(camera.target, camera.eye)) : dot(normal, camera.eye) + plane[3];
    if (!(front > 0)) {
        return std::nullopt;
    }
    Mat4 model;
    std::copy_n(t.begin(), 12, model.m.begin());
    const Mat4 clip = f.viewProjection * model;
    float x0 = 1, x1 = -1, y0 = 1, y1 = -1;
    for (int c = 0; c < 8; ++c) {
        const float x = c & 1 ? p.high[0] : p.low[0], y = c & 2 ? p.high[1] : p.low[1], z = c & 4 ? p.high[2] : p.low[2];
        const float* m = clip.m.data();
        const float w = m[12] * x + m[13] * y + m[14] * z + m[15];
        // A corner near or behind the camera can land anywhere on the screen.
        if (!(w >= f.nearZ)) {
            return MirrorGlass{plane, {-1, 1, -1, 1}};
        }
        const float sx = (m[0] * x + m[1] * y + m[2] * z + m[3]) / w, sy = (m[4] * x + m[5] * y + m[6] * z + m[7]) / w;
        x0 = std::min(x0, sx);
        x1 = std::max(x1, sx);
        y0 = std::min(y0, sy);
        y1 = std::max(y1, sy);
    }
    if (x1 < -1 || x0 > 1 || y1 < -1 || y0 > 1) {
        return std::nullopt;
    }
    // Two pixels more cover filtering and rounding. The mirror image is flipped left to right.
    const float margin = 4.0f / static_cast<float>(std::min(width, height));
    return MirrorGlass{plane, {std::max(-1.0f, -x1 - margin), std::min(1.0f, -x0 + margin), std::max(-1.0f, y0 - margin), std::min(1.0f, y1 + margin)}};
}

std::vector<MirrorImage> planMirrors(std::span<const MirrorGlass> glasses, int targets, std::vector<int>& glassImage) {
    std::vector<MirrorImage> images;
    glassImage.assign(glasses.size(), -1);
    // Panes side by side on one wall share their plane to rounding.
    const auto samePlane = [](const std::array<float, 4>& a, const std::array<float, 4>& b) {
        return a[0] * b[0] + a[1] * b[1] + a[2] * b[2] > 0.9999f && std::abs(a[3] - b[3]) < 0.001f;
    };
    for (std::size_t i = 0; i < glasses.size(); ++i) {
        const MirrorGlass& g = glasses[i];
        auto same = std::find_if(images.begin(), images.end(), [&](const MirrorImage& m) { return samePlane(m.plane, g.plane); });
        if (same == images.end()) {
            images.push_back({g.plane, g.area, -1});
            same = images.end() - 1;
        } else {
            auto& r = same->area;
            r = {std::min(r[0], g.area[0]), std::max(r[1], g.area[1]), std::min(r[2], g.area[2]), std::max(r[3], g.area[3])};
        }
        glassImage[i] = static_cast<int>(same - images.begin());
    }
    const auto overlap = [](const std::array<float, 4>& a, const std::array<float, 4>& b) {
        return a[0] < b[1] && b[0] < a[1] && a[2] < b[3] && b[2] < a[3];
    };
    for (std::size_t i = 0; i < images.size(); ++i) {
        for (int target = 0; target < targets && images[i].target < 0; ++target) {
            if (std::none_of(images.begin(), images.begin() + static_cast<std::ptrdiff_t>(i),
                             [&](const MirrorImage& m) { return m.target == target && overlap(m.area, images[i].area); })) {
                images[i].target = target;
            }
        }
    }
    for (int& image : glassImage) {
        if (image >= 0 && images[static_cast<std::size_t>(image)].target < 0) {
            image = -1;
        }
    }
    return images;
}

namespace {

// The poolWater-1 material's waves: 5 and 6 repeats a unit along x and y, each 0.01 high, at speed 3.
constexpr float kPoolRepeatX = 5, kPoolRepeatY = 6, kPoolWaveHeight = 0.01f, kPoolWaveSpeed = 3;
// The most the ripples move where a pool surface reads its mirror image, in texture units times w
// (see pool.frag.hlsl).
constexpr float kPoolRippleShift = 0.1f;
// The most murky water's blur reaches, in texture units, at full murk.
constexpr float kPoolMurkReach = 0.016f;
// See sea.vert.hlsl.
constexpr float kSeaWaveHeight = 0.002f;

// The object types of doors and arches, and of windows.
constexpr std::uint16_t kDoor = 8, kWindow = 9;

bool isOpening(const scene::Instance& instance) { return instance.objectType == kDoor || instance.objectType == kWindow; }

} // namespace

std::array<float, 4> poolMirrorArea(const FrameView& f, std::span<const Draw> blended, unsigned width, unsigned height) {
    constexpr std::array<float, 4> kWhole{-1, 1, -1, 1};
    float x0 = 1, x1 = -1, y0 = 1, y1 = -1, nearest = std::numeric_limits<float>::max(), murk = 0;
    bool any = false;
    for (const Draw& d : blended) {
        if (!d.material || !d.material->poolSurface) {
            continue;
        }
        const GpuPrimitive& p = *d.primitive;
        if (!p.hasBox || width == 0 || height == 0) {
            return kWhole;
        }
        Mat4 model;
        std::copy_n(d.instance->transform.m.begin(), 12, model.m.begin());
        const Mat4 clip = f.viewProjection * model;
        const float lift = 2 * kPoolWaveHeight;
        for (int c = 0; c < 8; ++c) {
            const float x = c & 1 ? p.high[0] : p.low[0], y = c & 2 ? p.high[1] : p.low[1], z = c & 4 ? p.high[2] + lift : p.low[2] - lift;
            const float* m = clip.m.data();
            const float w = m[12] * x + m[13] * y + m[14] * z + m[15];
            // A corner near or behind the camera can land anywhere on the screen.
            if (!(w >= f.nearZ)) {
                return kWhole;
            }
            const float sx = (m[0] * x + m[1] * y + m[2] * z + m[3]) / w, sy = (m[4] * x + m[5] * y + m[6] * z + m[7]) / w;
            x0 = std::min(x0, sx);
            x1 = std::max(x1, sx);
            y0 = std::min(y0, sy);
            y1 = std::max(y1, sy);
            nearest = std::min(nearest, w);
        }
        murk = std::max(murk, std::clamp(d.material->color[3], 0.0f, 1.0f));
        any = true;
    }
    if (!any) {
        return kWhole;
    }
    // Clip space is twice texture units. Two pixels more cover filtering and rounding.
    const float margin = 2 * kPoolRippleShift / nearest + 2 * kPoolMurkReach * murk + 4.0f / static_cast<float>(std::min(width, height));
    // The mirror is flipped left to right.
    return {std::max(-1.0f, -x1 - margin), std::min(1.0f, -x0 + margin), std::max(-1.0f, y0 - margin), std::min(1.0f, y1 + margin)};
}

std::optional<std::array<float, 4>> seaMirrorArea(const FrameView& f, std::span<const Draw> blended, unsigned width, unsigned height) {
    constexpr std::array<float, 4> kWhole{-1, 1, -1, 1};
    if (width == 0 || height == 0) {
        return kWhole;
    }
    std::optional<std::array<float, 4>> area;
    for (const Draw& d : blended) {
        if (!d.material || !d.material->skirtSea) {
            continue;
        }
        if (!d.primitive->cullable) {
            return kWhole;
        }
        Mat4 model;
        std::copy_n(d.instance->transform.m.begin(), 12, model.m.begin());
        const Mat4 clip = f.viewProjection * model;
        const float* m = clip.m.data();
        for (const auto& patch : d.primitive->patches) {
            float x0 = std::numeric_limits<float>::max(), x1 = std::numeric_limits<float>::lowest(), y0 = x0, y1 = x1, nearest = x0, farthest = x1;
            std::array<bool, 4> outside{true, true, true, true};
            for (int c = 0; c < 8; ++c) {
                const float x = c & 1 ? patch.high[0] : patch.low[0], y = c & 2 ? patch.high[1] : patch.low[1],
                            z = c & 4 ? patch.high[2] + kSeaWaveHeight : patch.low[2] - kSeaWaveHeight;
                const float cx = m[0] * x + m[1] * y + m[2] * z + m[3], cy = m[4] * x + m[5] * y + m[6] * z + m[7],
                            w = m[12] * x + m[13] * y + m[14] * z + m[15];
                outside = {outside[0] && cx < -w, outside[1] && cx > w, outside[2] && cy < -w, outside[3] && cy > w};
                nearest = std::min(nearest, w);
                farthest = std::max(farthest, w);
                x0 = std::min(x0, cx / w);
                x1 = std::max(x1, cx / w);
                y0 = std::min(y0, cy / w);
                y1 = std::max(y1, cy / w);
            }
            if (farthest < f.nearZ || std::ranges::any_of(outside, std::identity{})) {
                continue;
            }
            // A corner near or behind the camera can land anywhere on the screen.
            if (!(nearest >= f.nearZ)) {
                return kWhole;
            }
            // Its ripples move what it reads by up to one texture unit times w, and clip space is twice
            // texture units. Two pixels more cover filtering and rounding.
            const float margin = 2 / nearest + 4.0f / static_cast<float>(std::min(width, height));
            // The mirror is flipped left to right.
            const std::array<float, 4> read{std::max(-1.0f, -std::min(x1, 1.0f) - margin), std::min(1.0f, -std::max(x0, -1.0f) + margin),
                                            std::max(-1.0f, std::max(y0, -1.0f) - margin), std::min(1.0f, std::min(y1, 1.0f) + margin)};
            area = !area ? read : std::array<float, 4>{std::min((*area)[0], read[0]), std::max((*area)[1], read[1]), std::min((*area)[2], read[2]), std::max((*area)[3], read[3])};
        }
    }
    return area;
}

Mat4 narrowedTo(const Mat4& viewProjection, const std::array<float, 4>& area) {
    Mat4 r = viewProjection;
    const float* m = viewProjection.m.data();
    for (int axis = 0; axis < 2; ++axis) {
        const float low = area[static_cast<std::size_t>(axis * 2)], high = area[static_cast<std::size_t>(axis * 2 + 1)];
        if (!(high - low > 1e-6f)) {
            continue;
        }
        const float scale = 2 / (high - low), shift = (low + high) / (high - low);
        for (int c = 0; c < 4; ++c) {
            r.m[static_cast<std::size_t>(axis * 4 + c)] = scale * m[axis * 4 + c] - shift * m[12 + c];
        }
    }
    return r;
}

std::array<float, 12> skyCamera(const FrameView& f, float up) {
    const Camera& camera = *f.camera;
    const Vec3 forward = normalize(sub(camera.target, camera.eye));
    // A camera looking straight up or down takes its own up for the screen's sides.
    Vec3 side = cross(forward, {0, 0, 1});
    if (dot(side, side) < 1e-8f) {
        side = cross(forward, camera.up);
    }
    const Vec3 s = normalize(side);
    const Vec3 u = cross(s, forward);
    // A square-on view's rays all run the same way.
    const bool square = camera.orthographic[1] != camera.orthographic[0];
    const float ty = square ? 0 : std::tan(f.fovY / 2), tx = ty * f.aspect;
    const Vec3 middle = sub(sub(forward, scale(s, tx * camera.shiftX)), scale(u, ty * camera.shiftY));
    return {s[0] * tx, s[1] * tx, s[2] * tx, 0, u[0] * ty, u[1] * ty, u[2] * ty, 0, middle[0], middle[1], middle[2], up};
}

std::array<float, 12> mirroredSkyCamera(const FrameView& f, const std::array<float, 4>& plane) {
    auto sky = skyCamera(f, 1);
    const Vec3 n{plane[0], plane[1], plane[2]};
    for (std::size_t v = 0; v < 3; ++v) {
        const Vec3 d{sky[v * 4], sky[v * 4 + 1], sky[v * 4 + 2]};
        const Vec3 r = sub(d, scale(n, 2 * dot(n, d)));
        for (std::size_t k = 0; k < 3; ++k) {
            sky[v * 4 + k] = v == 0 ? -r[k] : r[k];
        }
    }
    return sky;
}

std::array<float, 12> mirroredSkyCamera(const FrameView& f) {
    auto sky = skyCamera(f, -1);
    for (int k = 0; k < 3; ++k) {
        sky[static_cast<std::size_t>(k)] = -sky[static_cast<std::size_t>(k)];
    }
    return sky;
}

int FramePlan::meshShown(const RendererState& s, const std::vector<GpuMesh>& meshes, std::size_t i) {
    const auto& instance = s.instances_[i];
    const int detail = instance.detailMesh;
    const bool ownMaterials = i < s.instanceMaterials_.size() && !s.instanceMaterials_[i].empty();
    return s.detailedTrees_ && detail >= 0 && static_cast<std::size_t>(detail) < meshes.size() && !ownMaterials ? detail : instance.mesh;
}

void FramePlan::refreshInstanceBlocks(RendererState& s, const ResourceQuery& q) {
    const auto& meshes = q.meshes();
    if (s.blockMeshes_ != meshes.data() || s.blockMeshCount_ != meshes.size()) {
        s.instanceBlocks_.clear();
        s.blockMeshes_ = meshes.data();
        s.blockMeshCount_ = meshes.size();
    }
    const std::size_t n = RendererState::kInstanceBlock;
    s.instanceBlocks_.resize((s.instances_.size() + n - 1) / n);
    for (std::size_t b = 0; b < s.instanceBlocks_.size(); ++b) {
        auto& block = s.instanceBlocks_[b];
        if (!block.dirty) {
            continue;
        }
        block = {};
        block.dirty = false;
        block.cullable = true;
        bool any = false;
        for (std::size_t i = b * n; i < std::min((b + 1) * n, s.instances_.size()); ++i) {
            const auto& instance = s.instances_[i];
            if (instance.mesh < 0 || static_cast<std::size_t>(instance.mesh) >= meshes.size()) {
                continue;
            }
            const GpuMesh& mesh = meshes[static_cast<std::size_t>(instance.mesh)];
            // Either of a plant's two meshes may be drawn.
            const bool detailed = instance.detailMesh >= 0 && static_cast<std::size_t>(instance.detailMesh) < meshes.size();
            const GpuMesh* detail = detailed ? &meshes[static_cast<std::size_t>(instance.detailMesh)] : nullptr;
            if (detail != nullptr && detail->primitives.empty()) {
                detail = nullptr;
            }
            if (mesh.primitives.empty() && detail == nullptr) {
                continue;
            }
            const auto allCullable = [](const GpuMesh& m) {
                return m.anyCullable && std::all_of(m.primitives.begin(), m.primitives.end(), [](const auto& p) { return p.cullable; });
            };
            const GpuMesh& first = mesh.primitives.empty() ? *detail : mesh;
            auto low = first.low, high = first.high;
            bool cullable = allCullable(first);
            if (detail != nullptr) {
                cullable = cullable && allCullable(*detail);
                for (std::size_t k = 0; k < 3; ++k) {
                    low[k] = std::min(low[k], detail->low[k]);
                    high[k] = std::max(high[k], detail->high[k]);
                }
            }
            if (!cullable) {
                block.cullable = false;
                break;
            }
            // The world box around the mesh box's placed corners.
            const auto& t = instance.transform.m;
            for (int c = 0; c < 8; ++c) {
                const float x = c & 1 ? high[0] : low[0], y = c & 2 ? high[1] : low[1], z = c & 4 ? high[2] : low[2];
                for (std::size_t k = 0; k < 3; ++k) {
                    const float v = t[k * 4] * x + t[k * 4 + 1] * y + t[k * 4 + 2] * z + t[k * 4 + 3];
                    block.low[k] = any ? std::min(block.low[k], v) : v;
                    block.high[k] = any ? std::max(block.high[k], v) : v;
                }
                any = true;
            }
        }
        if (!any) {
            block.cullable = false;
        }
        // A little room, so rounding never leaves out an instance its own test would keep.
        for (std::size_t k = 0; block.cullable && k < 3; ++k) {
            const float room = 0.001f * (block.high[k] - block.low[k]) + 0.01f;
            block.low[k] -= room;
            block.high[k] += room;
        }
    }
    refreshSkinBoxes(s, meshes);
}

std::optional<FramePlan::PartBox> FramePlan::posedPartBox(const RendererState& s, const ResourceQuery& q, std::size_t index) {
    const auto& instance = s.instances_[index];
    const auto& meshes = q.meshes();
    if (index >= s.jointBase_.size() || s.jointBase_[index] < 0 || instance.mesh < 0 || static_cast<std::size_t>(instance.mesh) >= meshes.size()) {
        return std::nullopt;
    }
    const auto joints = static_cast<std::size_t>(std::max(s.jointCount_[index], 0)), start = static_cast<std::size_t>(s.jointBase_[index]) * 12;
    if (start + joints * 12 > s.jointData_.size()) {
        return std::nullopt;
    }
    std::optional<PartBox> box;
    const auto& t = instance.transform.m;
    for (const auto& p : meshes[static_cast<std::size_t>(instance.mesh)].primitives) {
        if (!p.skinned || !p.hasBox) {
            continue;
        }
        for (std::size_t j = 0; j < joints; ++j) {
            const float* m = &s.jointData_[start + j * 12];
            for (int c = 0; c < 8; ++c) {
                const Vec3 at{c & 1 ? p.high[0] : p.low[0], c & 2 ? p.high[1] : p.low[1], c & 4 ? p.high[2] : p.low[2]};
                Vec3 posed{}, placed{};
                for (std::size_t k = 0; k < 3; ++k) {
                    posed[k] = m[k * 4] * at[0] + m[k * 4 + 1] * at[1] + m[k * 4 + 2] * at[2] + m[k * 4 + 3];
                }
                for (std::size_t k = 0; k < 3; ++k) {
                    placed[k] = t[k * 4] * posed[0] + t[k * 4 + 1] * posed[1] + t[k * 4 + 2] * posed[2] + t[k * 4 + 3];
                }
                if (!std::isfinite(dot(placed, placed))) {
                    return std::nullopt;
                }
                box = box ? *box : PartBox{placed, placed};
                for (std::size_t k = 0; k < 3; ++k) {
                    box->low[k] = std::min(box->low[k], placed[k]);
                    box->high[k] = std::max(box->high[k], placed[k]);
                }
            }
        }
    }
    return box;
}

void FramePlan::refreshSkinBoxes(RendererState& s, const std::vector<GpuMesh>& meshes) {
    s.skinBoxes_.resize(s.instances_.size());
    for (std::size_t i = 0; i < s.instances_.size(); ++i) {
        auto& box = s.skinBoxes_[i];
        box = {};
        const auto& instance = s.instances_[i];
        if (i >= s.jointBase_.size() || s.jointBase_[i] < 0 || instance.mesh < 0 || static_cast<std::size_t>(instance.mesh) >= meshes.size()) {
            continue;
        }
        const int jointCount = s.jointCount_[i];
        const auto jointStart = static_cast<std::size_t>(s.jointBase_[i]) * 12;
        if (jointCount <= 0 || jointStart + static_cast<std::size_t>(jointCount) * 12 > s.jointData_.size()) {
            continue;
        }
        // The rest box around every skinned part with its morphs, if all can be bounded.
        std::array<float, 3> low{}, high{};
        bool any = false, bounded = true;
        for (const auto& p : meshes[static_cast<std::size_t>(instance.mesh)].primitives) {
            if (!p.skinned) {
                continue;
            }
            if (!p.skinBounded || !p.hasBox || p.mostJoint >= jointCount) {
                bounded = false;
                break;
            }
            for (std::size_t k = 0; k < 3; ++k) {
                low[k] = any ? std::min(low[k], p.morphLow[k]) : p.morphLow[k];
                high[k] = any ? std::max(high[k], p.morphHigh[k]) : p.morphHigh[k];
            }
            any = true;
        }
        if (!bounded || !any) {
            continue;
        }
        // Morph weights outside 0 to 1 push vertices past the morph box.
        if (i < s.morphBase_.size() && s.morphBase_[i] >= 0) {
            const auto start = static_cast<std::size_t>(s.morphBase_[i]) * 12;
            const auto room = static_cast<std::size_t>(s.morphRoom_[i]);
            if (start + room > s.jointData_.size() ||
                std::any_of(s.jointData_.begin() + static_cast<std::ptrdiff_t>(start), s.jointData_.begin() + static_cast<std::ptrdiff_t>(start + room),
                            [](float w) { return !(w >= 0 && w <= 1); })) {
                continue;
            }
        }
        // Each joint's copy of the rest box, and the model origin for weights that add up to less than 1.
        std::array<float, 3> posedLow{}, posedHigh{};
        for (int j = 0; j < jointCount; ++j) {
            const float* m = &s.jointData_[jointStart + static_cast<std::size_t>(j) * 12];
            for (int c = 0; c < 8; ++c) {
                const float x = c & 1 ? high[0] : low[0], y = c & 2 ? high[1] : low[1], z = c & 4 ? high[2] : low[2];
                for (std::size_t k = 0; k < 3; ++k) {
                    const float v = m[k * 4] * x + m[k * 4 + 1] * y + m[k * 4 + 2] * z + m[k * 4 + 3];
                    posedLow[k] = std::min(posedLow[k], v);
                    posedHigh[k] = std::max(posedHigh[k], v);
                }
            }
        }
        const auto& t = instance.transform.m;
        bool first = true;
        for (int c = 0; c < 8; ++c) {
            const float x = c & 1 ? posedHigh[0] : posedLow[0], y = c & 2 ? posedHigh[1] : posedLow[1], z = c & 4 ? posedHigh[2] : posedLow[2];
            for (std::size_t k = 0; k < 3; ++k) {
                const float v = t[k * 4] * x + t[k * 4 + 1] * y + t[k * 4 + 2] * z + t[k * 4 + 3];
                box.low[k] = first ? v : std::min(box.low[k], v);
                box.high[k] = first ? v : std::max(box.high[k], v);
            }
            first = false;
        }
        if (!std::all_of(box.low.begin(), box.low.end(), [](float v) { return std::isfinite(v); }) ||
            !std::all_of(box.high.begin(), box.high.end(), [](float v) { return std::isfinite(v); })) {
            continue;
        }
        for (std::size_t k = 0; k < 3; ++k) {
            const float room = 0.001f * (box.high[k] - box.low[k]) + 0.01f;
            box.low[k] -= room;
            box.high[k] += room;
        }
        box.valid = true;
    }
}

namespace {

// How many pixels one unit of a mesh covers where its instance stands. `clip` takes the mesh to the
// view. 0 when that is behind the camera.
float pixelsPerUnit(const Mat4& clip, float height) {
    const float depth = clip.m[15];
    return depth > 0 ? std::hypot(clip.m[4], clip.m[5], clip.m[6]) / depth * height / 2 : 0;
}

// The list with the fewest triangles whose surface is less than a pixel off, or null for the full one.
const GpuPrimitive::Lighter* lighterList(const GpuPrimitive& p, float pixels) {
    constexpr float kMostPixels = 0.7f;
    const GpuPrimitive::Lighter* chosen = nullptr;
    for (const auto& list : p.lighter) {
        if (pixels > 0 && list.distance * pixels <= kMostPixels) {
            chosen = &list;
        }
    }
    return chosen;
}

} // namespace

void FramePlan::collectDraws(const RendererState& s, const ResourceQuery& q, const FrameView& f, std::vector<Draw>& opaque,
                             std::vector<Draw>& layers, std::vector<Draw>& blended) {
    thread_local std::vector<float> depths;
    const auto& meshes = q.meshes();
    // Without projected shadows the game falls back to the models' own shadow groups.
    const bool objectShadows = s.capabilities().projectedShadows;
    // A picture of some instances draws them even while the window shows only the UI.
    const bool drawn = s.drawScene_ || s.instancesOnly_;
    const bool blocksReady = s.instanceBlocks_.size() * RendererState::kInstanceBlock >= s.instances_.size() &&
                             s.blockMeshes_ == meshes.data() && s.blockMeshCount_ == meshes.size();
    for (std::size_t i = 0; drawn && i < s.instances_.size(); ++i) {
        if (blocksReady && i % RendererState::kInstanceBlock == 0) {
            const auto& block = s.instanceBlocks_[i / RendererState::kInstanceBlock];
            if (block.cullable && !block.dirty && boxOutside(f.viewProjection, block.low, block.high)) {
                i += RendererState::kInstanceBlock - 1;
                continue;
            }
        }
        const auto& instance = s.instances_[i];
        if (instance.mesh < 0 || static_cast<std::size_t>(instance.mesh) >= meshes.size() || (i < s.visible_.size() && !s.visible_[i])) {
            continue;
        }
        Mat4 model;
        std::copy_n(instance.transform.m.begin(), 12, model.m.begin());
        const Mat4 clip = f.viewProjection * model;
        const GpuMesh& mesh = meshes[static_cast<std::size_t>(meshShown(s, meshes, i))];
        const InView meshInView = mesh.anyCullable ? boxInView(clip, mesh.low, mesh.high) : InView::Inside;
        const bool skinOutside = i < s.skinBoxes_.size() && s.skinBoxes_[i].valid && boxOutside(f.viewProjection, s.skinBoxes_[i].low, s.skinBoxes_[i].high);
        const std::size_t firstBlended = blended.size();
        const float pixels = pixelsPerUnit(clip, f.height);
        for (const auto& p : mesh.primitives) {
            if (p.skinned && (skinOutside || i >= s.jointBase_.size() || s.jointBase_[i] < 0 || !q.skinReady(p.buffers))) {
                continue;
            }
            if (p.cullable && meshInView != InView::Inside &&
                (meshInView == InView::Outside || boxOutside(clip, p.low, p.high))) {
                continue;
            }
            if (p.shadowGroup && (objectShadows ? !scene::objectshadow::showsShadowGroups(scene::objectshadow::inForce(instance.shadow, instance.shadowFacts, s.shadowOptions_))
                                                : !s.shadowOptions_.groups)) {
                continue;
            }
            // Only lot objects' wall shadows wait for a wall. The neighborhood shows them all.
            if (p.wallShadow != 0 && instance.object != 0 && !scene::wallShadowShown(p.wallShadow, i < s.visible_.size() ? s.visible_[i] : std::uint8_t{0})) {
                continue;
            }
            const GpuPrimitive::Lighter* lighter = lighterList(p, pixels);
            if (lighter && lighter->count == 0) {
                continue;
            }
            int material = p.material;
            if (i < s.instanceMaterials_.size() && p.source < s.instanceMaterials_[i].size()) {
                material = s.instanceMaterials_[i][p.source];
                if (material == scene::kHiddenMaterial) {
                    continue;
                }
            }
            const scene::Material* m = material >= 0 && static_cast<std::size_t>(material) < s.materials_.size()
                                           ? &s.materials_[static_cast<std::size_t>(material)]
                                           : nullptr;
            if (m && !shownNow(s, *m)) {
                continue;
            }
            const auto alpha = m ? m->alpha : scene::AlphaMode::Opaque;
            // As in the game, a shape colour turns materials to blending. A solid one doesn't, unless its look
            // is added to what is behind.
            const bool shapeBlends = instance.shapeColor.has_value() && (!instance.shapeSolid || instance.refusedLook);
            const bool blends = alpha == scene::AlphaMode::Blend || alpha == scene::AlphaMode::Add || alpha == scene::AlphaMode::Sum ||
                                alpha == scene::AlphaMode::Brighten ||
                                (shapeBlends && (!m || m->takesShapeColor));
            const float sortDepth = blends && p.hasBox ? nearestDepth(clip, p.low, p.high, f.nearZ) : clip.m[15];
            // Turned to blend mode, a material is drawn on its blended layer, 17 above its opaque one,
            // as the game's material scripts number it. So a fading object sorts by depth among the
            // other blended surfaces instead of before them all.
            const bool ownBlend = alpha == scene::AlphaMode::Blend || alpha == scene::AlphaMode::Add || alpha == scene::AlphaMode::Sum ||
                                  alpha == scene::AlphaMode::Brighten;
            constexpr int kBlendedLayerStep = 17;
            const int layer = (m ? m->layer : 0) + (blends && !ownBlend ? kBlendedLayerStep : 0);
            (blends ? blended : alpha == scene::AlphaMode::Layer ? layers : opaque)
                .push_back({&p, &instance, m, layer, sortDepth, instance.sunOn(p.source, q.lightMapFade()), lighter});
        }
        // The game draws an object's blended surfaces of one layer by their groups' sort numbers, the
        // lowest first, and those with the same number from the farthest, and those as far by their
        // groups, the last first. A Sim's hair needs this, as its strands write depth. Their depths are
        // handed out again, the farthest to the first, so they keep that order among other objects' surfaces.
        const auto own = blended.begin() + static_cast<std::ptrdiff_t>(firstBlended);
        std::stable_sort(own, blended.end(), [](const Draw& a, const Draw& b) {
            if (a.layer != b.layer) {
                return a.layer < b.layer;
            }
            if (a.primitive->alphaSort != b.primitive->alphaSort) {
                return a.primitive->alphaSort < b.primitive->alphaSort;
            }
            return a.depth != b.depth ? a.depth > b.depth : a.primitive->groupIndex > b.primitive->groupIndex;
        });
        for (auto run = own; run != blended.end();) {
            const auto end = std::find_if(run, blended.end(), [&](const Draw& d) { return d.layer != run->layer; });
            depths.clear();
            for (auto it = run; it != end; ++it) {
                depths.push_back(it->depth);
            }
            std::sort(depths.begin(), depths.end(), std::greater<>());
            for (std::size_t k = 0; run != end; ++run, ++k) {
                run->depth = depths[k];
            }
        }
    }
    // Within a layer, surfaces sharing a material go together, as binding textures again costs more
    // than the sort. The game also sorts by shader and geometry. A lot's roofs go first in the order
    // placed, as their pieces can lie in one plane, where whichever comes last shows.
    std::stable_sort(opaque.begin(), opaque.end(), [](const Draw& a, const Draw& b) {
        if (a.layer != b.layer) {
            return a.layer < b.layer;
        }
        const bool aRoof = a.instance->part == scene::Part::Roof, bRoof = b.instance->part == scene::Part::Roof;
        if (aRoof || bRoof) {
            return aRoof && !bRoof;
        }
        if (a.primitive->skinned != b.primitive->skinned) {
            return b.primitive->skinned;
        }
        if (a.material != b.material) {
            return std::less<>{}(a.material, b.material);
        }
        if (a.primitive->buffers != b.primitive->buffers) {
            return a.primitive->buffers < b.primitive->buffers;
        }
        return a.firstIndex() < b.firstIndex();
    });
    std::stable_sort(blended.begin(), blended.end(),
                     [](const Draw& a, const Draw& b) { return a.layer != b.layer ? a.layer < b.layer : a.depth > b.depth; });
}

namespace {

// Whether a draw can be one of several. Water, mirrors and outlined shapes are drawn in their own ways.
bool repeats(const Draw& d) {
    const scene::Material* m = d.material;
    return !d.primitive->skinned && (!m || (!m->pondWater && !m->skirtSea && !m->poolSurface && !m->mirror && !m->cel && !m->wireframe));
}

// Whether two draws' uniforms and textures differ only in the model matrix.
bool sameButPlace(const DrawUniforms& a, const DrawUniforms& b) {
    constexpr std::size_t kAfter = offsetof(VertexUniforms, ambient);
    const auto after = [](const DrawUniforms& u) { return std::as_bytes(std::span(&u.vertex.frame, 1)).subspan(kAfter); };
    return std::memcmp(after(a).data(), after(b).data(), sizeof(VertexUniforms) - kAfter) == 0 &&
           std::memcmp(&a.fragment, &b.fragment, sizeof(a.fragment)) == 0 && a.samplers == b.samplers;
}

} // namespace

void FramePlan::repeatedDraws(std::span<const Draw> list, std::span<const DrawUniforms> uniforms, std::vector<RepeatedDraw>& repeated,
                              std::vector<Place>& places) {
    repeated.clear();
    places.clear();
    const std::size_t count = std::min(list.size(), uniforms.size());
    for (std::size_t first = 0; first < count;) {
        const Draw& d = list[first];
        std::size_t end = first + 1;
        if (repeats(d)) {
            while (end < count && list[end].primitive == d.primitive && list[end].lighter == d.lighter && list[end].material == d.material &&
                   sameButPlace(uniforms[first], uniforms[end])) {
                ++end;
            }
        }
        if (end - first > 1) {
            repeated.push_back({first, end - first, places.size()});
            for (std::size_t i = first; i < end; ++i) {
                std::copy_n(list[i].instance->transform.m.begin(), 12, places.emplace_back().begin());
            }
        }
        first = end;
    }
}

namespace {

std::array<double, 2> reached(const scene::TextureMotion::Part& part, double seconds) {
    using Wave = scene::TextureMotion::Wave;
    const double cycles = seconds * part.speed, passed = cycles - std::floor(cycles);
    const double at = part.wave == Wave::Sawtooth ? passed
                      : part.wave == Wave::Sine   ? (std::sin(passed * 2 * std::numbers::pi) + 1) / 2
                                                  : 2 * std::abs(passed - 0.5);
    return {part.from[0] * (1 - at) + part.to[0] * at, part.from[1] * (1 - at) + part.to[1] * at};
}

TextureCoordinates moved(const scene::TextureMotion& motion, double seconds) {
    double rows[2][3] = {{1, 0, 0}, {0, 1, 0}};
    if (motion.slide.speed != 0) {
        const auto by = reached(motion.slide, seconds);
        rows[0][2] = by[0];
        rows[1][2] = by[1];
    }
    if (motion.turn.speed != 0) {
        const double angle = reached(motion.turn, seconds)[0] * 2 * std::numbers::pi, c = std::cos(angle), s = std::sin(angle);
        const double u = rows[0][2] - motion.origin[0], v = rows[1][2] - motion.origin[1];
        rows[0][0] = rows[1][1] = c;
        rows[0][1] = -s;
        rows[1][0] = s;
        rows[0][2] = c * u - s * v + motion.origin[0];
        rows[1][2] = s * u + c * v + motion.origin[1];
    }
    if (motion.scale.speed != 0) {
        const double size = reached(motion.scale, seconds)[0];
        for (std::size_t i = 0; i < 2; ++i) {
            rows[i][0] *= size;
            rows[i][1] *= size;
            rows[i][2] = (rows[i][2] - motion.origin[i]) * size + motion.origin[i];
        }
    }
    const auto number = [&](std::size_t row, std::size_t column) { return static_cast<float>(rows[row][column]); };
    return {{number(0, 0), number(1, 1), number(0, 2), number(1, 2)}, {number(0, 1), number(1, 0)}};
}

} // namespace

TextureCoordinates showTexture(const scene::Material* m, double seconds) {
    if (m && m->textureMotion) {
        return moved(*m->textureMotion, seconds);
    }
    TextureCoordinates shown;
    if (!m || m->tiles < 1 || m->tileRows < 1) {
        return shown;
    }
    auto& uvTile = shown.tile;
    const double columns = m->tiles, count = columns * m->tileRows;
    const double frames = std::floor(seconds * m->tileSpeed);
    const double frame = frames - std::floor(frames / count) * count;
    const double row = std::floor(frame / columns);
    uvTile[0] = static_cast<float>(1 / columns);
    uvTile[1] = static_cast<float>(1.0 / m->tileRows);
    uvTile[2] = static_cast<float>((frame - row * columns) / columns);
    uvTile[3] = static_cast<float>(row / m->tileRows);
    return shown;
}

std::array<float, 4> swingAt(const scene::Material* m, const std::optional<std::array<float, 4>>& shapeColor, double seconds) {
    if (!m || !m->swing) {
        return {};
    }
    using Kind = scene::Swing::Kind;
    const scene::Swing& swing = *m->swing;
    // In the original a wing's beat moves on with each picture drawn. This is its speed at 60 pictures a second.
    constexpr double kPicturesASecond = 60, kStartTurn = 6.28, kFishBeat = 10;
    double angle = 0, reach = swing.reach;
    if (swing.kind == Kind::Wings) {
        const auto beat = shapeColor.value_or(std::array<float, 4>{});
        angle = seconds * kPicturesASecond * beat[0] + beat[3] * kStartTurn;
        reach *= beat[1];
    } else {
        angle = (seconds * swing.speed + swing.start) * (swing.kind == Kind::Banner ? -kFishBeat : kFishBeat);
    }
    return {static_cast<float>(static_cast<int>(swing.kind) + 1), static_cast<float>(std::fmod(angle, 2 * std::numbers::pi)), static_cast<float>(reach), 0};
}

DrawUniforms FramePlan::uniformsFor(const RendererState& s, const ResourceQuery& q, const FrameView& f, const Draw& d, int blend) {
    DrawUniforms u;
    SkinnedUniforms& vu = u.vertex;
    std::copy(f.viewProjection.m.begin(), f.viewProjection.m.end(), vu.frame.viewProjection);
    const auto& t = d.instance->transform.m;
    const float model[16] = {t[0], t[1], t[2], t[3], t[4], t[5], t[6], t[7], t[8], t[9], t[10], t[11], 0, 0, 0, 1};
    std::copy(std::begin(model), std::end(model), vu.frame.model);
    std::copy(f.camera->eye.begin(), f.camera->eye.end(), vu.frame.eye);
    std::ranges::copy(swingAt(d.material, d.instance->shapeColor, s.time_), vu.frame.swing);
    if (const scene::Material* lit = d.material; s.specularHighlights_ && lit && lit->specPower > 0 && !lit->simLighting) {
        std::copy(lit->specCoef.begin(), lit->specCoef.end(), vu.frame.specular);
        vu.frame.specular[3] = lit->specPower;
    }
    const scene::Material* m = d.material;
    if (m && m->depthOffset != 0) {
        // The camera's near plane is the game's, so the same step in depth moves it as far.
        constexpr float kDepthStep = 1.0f / 32768;
        vu.frame.celHalf[3] = static_cast<float>(m->depthOffset) * kDepthStep;
    }
    const bool skirt = d.instance->part == scene::Part::Skirt;
    const scene::ObjectLighting* lighting = s.objectLighting_ ? &*s.objectLighting_ : nullptr;
    const auto& parts = d.instance->partLightSets;
    const int set = d.primitive->source < parts.size() ? parts[d.primitive->source] : d.instance->lightSet;
    // A portrait lights everything it draws with its own lights, not the room's.
    if (!s.ownLights_ && set >= 0 && static_cast<std::size_t>(set) < s.lightSets_.size()) {
        lighting = &s.lightSets_[static_cast<std::size_t>(set)];
    }
    // A Sim outdoors also gets the lighting state's Sim-only lights.
    if (lighting && !lighting->simLights.empty() && d.instance->lightGroup == scene::LightGroup::Sims) {
        lighting = &simLightingFor(*lighting);
    }
    // A neighbor's real house keeps its roofs' materials but not their part.
    const bool roof = (d.instance->part == scene::Part::Roof || d.instance->neighborHouse) && m && m->roofLight && s.objectLighting_;
    // A roof's underside, trim and edges: standard materials, lit as objects outdoors.
    const bool roofEdge = d.instance->part == scene::Part::Roof && m && !m->roofLight && !m->unlit && s.objectLighting_;
    // As the game's standard and Sim materials: on lit surfaces with tangents, the first lights per
    // pixel, through the normal map. Sims' even without one.
    const bool bumps = bumpsShown(s, d);
    const int normalMap = bumps && d.primitive->tangents && m && m->normalMap >= 0 && q.hasImage(m->normalMap) ? m->normalMap : -1;
    const bool bumped = bumps && d.primitive->tangents && m && !m->unlit && (normalMap >= 0 || m->simLighting);
    if (roof || roofEdge || (d.instance->litOutdoors && s.objectLighting_)) {
        lighting = &*s.objectLighting_;
    }
    if (lighting && (d.instance->part == scene::Part::Object || skirt || roof || roofEdge || d.instance->litOutdoors)) {
        setLights(s, u, d, *lighting, skirt, roof, bumped);
    }
    if (d.primitive->skinned) {
        vu.jointBase = static_cast<std::uint32_t>(s.jointBase_[static_cast<std::size_t>(d.instance - s.instances_.data())]);
        vu.morphRow = s.morphRow(static_cast<std::size_t>(d.instance - s.instances_.data()));
        const auto eyes = s.eyesOf(static_cast<std::size_t>(d.instance - s.instances_.data()));
        std::copy(eyes.begin(), eyes.end(), vu.eyes);
    }
    setMaterial(s, q, u, f, d, blend, normalMap, lighting);
    return u;
}

bool FramePlan::bumpsShown(const RendererState& s, const Draw& d) {
    const scene::Part part = d.instance->part;
    const bool floorOrWall = part == scene::Part::Floor || part == scene::Part::Wall || part == scene::Part::WallHub;
    const bool byDetail = floorOrWall || (d.material && d.material->simLighting);
    return s.bumpMapping_ && (!byDetail || s.materialDetailBumps_);
}

bool FramePlan::sunShades(const RendererState& s, const Draw& d) {
    return s.sunSeen_ && s.shadows_.sunLight && !d.instance->neighborHouse;
}

void FramePlan::setLights(const RendererState& s, DrawUniforms& u, const Draw& d, const scene::ObjectLighting& l, bool skirt, bool roof,
                          bool bumped) {
    SkinnedUniforms& vu = u.vertex;
    const scene::Material* m = d.material;
    for (std::size_t k = 0; k < 3; ++k) {
        vu.frame.ambient[k] = l.ambient[k];
        if (skirt || roof) {
            // The skirt's and roofs' ambient: a quarter of it as a byte (the device's ambient),
            // times the material's ambient (the skirt's own, a roof's four times its diffuse).
            const float device = std::round(std::clamp(l.ambient[k] / 4, 0.0f, 1.0f) * 255) / 255;
            vu.frame.ambient[k] = skirt ? device * d.instance->skirtAmbient : device * 4;
        }
    }
    if (s.highlightObject_ != 0 && d.instance->part == scene::Part::Object && d.instance->object == s.highlightObject_) {
        for (std::size_t k = 0; k < 3; ++k) {
            vu.frame.ambient[k] += s.highlightAmbient_;
        }
    }
    // The shape-coloured surfaces of a refused object, or one for sale, get full white ambient. The
    // rest, such as its ground shadow, draw as they are.
    if ((d.instance->refusedLook || (d.instance->whiteAmbient && d.instance->shapeColor)) && (!d.material || d.material->takesShapeColor)) {
        for (std::size_t k = 0; k < 3; ++k) {
            vu.frame.ambient[k] += 1.0f;
        }
    }
    vu.frame.ambient[3] = skirt ? 3.0f : 1.0f;
    if (skirt) {
        std::copy(d.instance->skirtScale.begin(), d.instance->skirtScale.end(), vu.frame.thumbnail);
        // Which lights are suns, a bit each, for the shadow past the lot's edge. While the light fades
        // into a new state both states' suns are there.
        int suns = 0;
        for (std::size_t i = 0; i < kObjectLights && i < l.lights.size(); ++i) {
            if (l.lights[i].sun) {
                suns |= 1 << i;
            }
        }
        vu.frame.thumbnail[3] = static_cast<float>(suns);
    } else if (roof) {
        // The vertex colour clamped, then doubled by the texture stage: the same as a thumbnail.
        vu.frame.thumbnail[0] = m->color[0];
        vu.frame.thumbnail[1] = m->color[1];
        vu.frame.thumbnail[2] = m->color[2];
        vu.frame.thumbnail[3] = 0.5f;
    } else if (l.thumbnailScale > 0) {
        const auto c = m ? m->color : std::array<float, 4>{1, 1, 1, 1};
        vu.frame.thumbnail[0] = c[0];
        vu.frame.thumbnail[1] = c[1];
        vu.frame.thumbnail[2] = c[2];
        vu.frame.thumbnail[3] = l.thumbnailScale;
    }
    if (bumped && !skirt && !roof && l.thumbnailScale <= 0) {
        const auto chosen = scene::perPixelLights(l, kObjectLights);
        vu.frame.pixelLights[0] = static_cast<float>(chosen.size());
        for (std::size_t k = 0; k < chosen.size(); ++k) {
            vu.frame.pixelLights[k + 1] = static_cast<float>(chosen[k]);
        }
    }
    for (std::size_t i = 0; i < kObjectLights && i < l.lights.size(); ++i) {
        const auto& light = l.lights[i];
        std::copy(light.direction.begin(), light.direction.end(), vu.frame.lightDirections[i]);
        if (light.point) {
            vu.frame.lightDirections[i][3] = light.range * light.range;
            std::copy(light.position.begin(), light.position.end(), vu.frame.lightPositions[i]);
            vu.frame.lightPositions[i][3] = light.falloff;
            vu.frame.lightCones[i][3] = light.softReach ? 0.35f : 0.0f;
            if (light.spot) {
                const float width = light.coneInner - light.coneOuter;
                vu.frame.lightCones[i][0] = light.coneOuter;
                vu.frame.lightCones[i][1] = width > 1e-6f ? 1 / width : 1e6f;
                vu.frame.lightCones[i][2] = 1;
            }
        }
        const bool seen = light.sun && !light.point && sunShades(s, d);
        if (seen) {
            vu.frame.lightPositions[i][3] = 1;
        }
        const float share = !light.sun || skirt ? 1.0f : seen ? (d.instance->sunTest == scene::SunTest::NoSun ? 0.0f : 1.0f) : d.sun;
        for (std::size_t k = 0; k < 3; ++k) {
            vu.frame.lightColors[i][k] = light.color[k] * share;
        }
        vu.frame.lightColors[i][3] = light.highlights ? 1.0f : 0.0f;
    }
}

bool FramePlan::depthFirst(const Draw& d, const DrawUniforms& u) {
    const bool water = d.material && (d.material->pondWater || d.material->poolSurface || d.material->skirtSea);
    const bool aroundNeighbors = u.fragment.neighborLight[3] > 1.5f && u.fragment.neighborLight[3] < 2.5f;
    const bool openByCursor = u.fragment.snowRepeat[3] > 0.5f;
    return !water && !aroundNeighbors && !openByCursor && u.fragment.skinLight[1] < 0.5f;
}

bool FramePlan::writesDepthFirst(const Draw& d) {
    const scene::Material* m = d.material;
    // What doesn't show at alpha 0 may not hide what is behind it.
    if (!d.instance->shapeColor || (*d.instance->shapeColor)[3] <= 0 || (m != nullptr && !m->takesShapeColor)) {
        return false;
    }
    if (d.instance->refusedLook || m == nullptr) {
        return true;
    }
    // A particle model blends and writes depth in one pass.
    if (m->neverWritesDepth || (m->blendWritesDepth && m->takesParticleColour)) {
        return false;
    }
    const bool blendMode = m->alpha == scene::AlphaMode::Opaque || m->alpha == scene::AlphaMode::Blend;
    const auto named = [&](const char* word) { return m->name.find(word) != std::string::npos; };
    return blendMode && !named("book") && !named("teddybear") && !named("bed");
}

float FramePlan::depthFirstCutoff(const Draw& d, const DrawUniforms& u) {
    if (d.material == nullptr || !d.material->blendedHair || !d.instance->shapeColor) {
        return u.fragment.alphaCutoff;
    }
    return 127.5f / 255 * (*d.instance->shapeColor)[3];
}

bool FramePlan::addsForLook(const Draw& d) {
    return d.instance->refusedLook || (d.instance->shapeAdds && d.instance->shapeColor && (!d.material || d.material->takesShapeColor));
}

std::size_t FramePlan::endOfLayer(std::span<const Draw> blended, std::size_t from, int layer) {
    while (from < blended.size() && blended[from].layer <= layer) {
        ++from;
    }
    return from;
}

float FramePlan::particleAlphaReference(std::uint8_t draw) {
    return (draw == effects::ParticleBlock::DepthDecal ? 128.0f : 1.0f) / 255;
}

void FramePlan::setMaterial(const RendererState& s, const ResourceQuery& q, DrawUniforms& u, const FrameView& f, const Draw& d, int blend,
                            int normalMap, const scene::ObjectLighting* lighting) {
    const SkinnedUniforms& vu = u.vertex;
    FragmentUniforms& fu = u.fragment;
    const scene::Material* m = d.material;
    const auto c = m ? m->color : std::array<float, 4>{0.8f, 0.8f, 0.8f, 1};
    std::copy(c.begin(), c.end(), fu.color);
    // At night a neighborhood building's material is its texture alone, times a shape colour.
    const bool bare = m && m->bareAtNight && atNight(s);
    if (bare) {
        fu.color[0] = fu.color[1] = fu.color[2] = 1;
    }
    if (m && m->nightBrightness != 1 && atNight(s)) {
        for (std::size_t i = 0; i < 3; ++i) {
            fu.color[i] *= m->nightBrightness;
        }
    }
    if (lighting && m && m->takesTextureLight) {
        for (std::size_t i = 0; i < 3; ++i) {
            fu.color[i] *= lighting->textureLight[i];
        }
    }
    if (lighting && m && m->mirror && lighting->glassColor) {
        std::copy(lighting->glassColor->begin(), lighting->glassColor->end(), fu.color);
    }
    if (d.instance->part == scene::Part::Skirt) {
        fu.neighborLight[3] = 2;
    }
    if (const auto& shape = d.instance->shapeColor; shape && (!m || m->takesShapeColor)) {
        for (std::size_t i = 0; i < 4; ++i) {
            fu.color[i] *= (*shape)[i];
        }
    }
    fu.sunDirection[0] = f.sun[0];
    fu.sunDirection[1] = f.sun[1];
    fu.sunDirection[2] = f.sun[2];
    fu.sunDirection[3] = m ? static_cast<float>(static_cast<int>(m->textureUse)) : 0.0f;
    // A pool's floor or wall takes the outdoors' texture light for its caustics.
    if (m && m->caustics != 0 && s.poolCaustics_) {
        fu.caustics[0] = static_cast<float>(m->caustics);
        const auto light = s.objectLighting_ ? s.objectLighting_->textureLight : std::array<float, 3>{1, 1, 1};
        std::copy(light.begin(), light.end(), fu.caustics + 1);
        if (m->caustics == 2 && s.objectLighting_ && !s.objectLighting_->lights.empty()) {
            const auto toSun = normalize(s.objectLighting_->lights.front().direction);
            u.vertex.frame.cel[0] = -1;
            std::copy(toSun.begin(), toSun.end(), u.vertex.frame.celLight);
        }
    }
    TextureRef texture{TextureRef::Kind::White, 0};
    if (m && m->image >= 0 && q.hasImage(m->image)) {
        texture = {TextureRef::Kind::Image, m->image};
        fu.hasTexture = 1;
    }
    // A see-through shape colour lowers a masked material's reference to 40, as the game's standard
    // material does, so a fading tree's leaves don't all go at half its alpha.
    const bool fadingMask = m && m->alpha == scene::AlphaMode::Mask && m->takesShapeColor && d.instance->shapeColor && (*d.instance->shapeColor)[3] < 1;
    fu.alphaCutoff = !m                                     ? 0.0f
                     : fadingMask                           ? 39.5f / 255
                     : m->alpha == scene::AlphaMode::Mask  ? m->alphaReference
                     : m->alpha == scene::AlphaMode::Layer ? m->alphaReference
                     : m->alpha == scene::AlphaMode::Add   ? 1.0f / 255   // as the game's particles
                     : m->alpha == scene::AlphaMode::Sum   ? 0.0f         // its alpha plays no part
                     : m->alpha == scene::AlphaMode::Brighten ? m->alphaReference
                     : m->blendedHair                      ? 60.5f / 255  // the game keeps alpha above 60
                     : blend                               ? 0.01f
                                                           : 0.0f;
    fu.unlit = m && m->unlit ? 1.0f : 0.0f;
    if (bare) {
        fu.unlit = 1;
    }
    fu.alphaReplicate = m && m->alphaReplicate && fu.hasTexture > 0 ? (m->alphaDoubled ? 2.0f : 1.0f) : 0.0f;
    // A lot's floors and walls: lit by their light map alone.
    TextureRef lightMap{TextureRef::Kind::White, 0};
    std::optional<TextureRef> lightMapFrom;
    TextureRef incidence{TextureRef::Kind::White, 0};
    fu.lightMapFade = 1;
    if (const int i = d.instance->lightMap; d.primitive->lightMapped && i >= 0 && q.hasImage(i)) {
        lightMap = {TextureRef::Kind::Image, i};
        if (q.hasFadeFrom(i)) {
            lightMapFrom = TextureRef{TextureRef::Kind::FadeFrom, i};
            fu.lightMapFade = q.lightMapFade();
        }
        fu.lightMap[0] = d.instance->lightMapGain;
        fu.lightMap[1] = d.instance->lightMapOnly ? 1.0f : 0.0f;
        fu.lightMap[2] = d.instance->lightMapMultiply ? 1.0f : 0.0f;
        // Floors and the lot's terrain take the projected shadows of the Sims on their storey. Only on
        // the ground storey does the light map fade them where the buildings shade the sun. Higher
        // storeys get the full shadow colour.
        if (d.instance->part == scene::Part::Floor || d.instance->lightMapMultiply) {
            const int level = d.instance->lightMapMultiply ? s.shadows_.groundLevel : d.instance->level;
            fu.shadowReceiver[0] = 1;
            fu.shadowReceiver[1] = static_cast<float>(level);
            fu.shadowReceiver[2] = level == s.shadows_.groundLevel ? 1.0f : 0.0f;
            fu.shadowReceiver[3] = d.instance->part == scene::Part::Floor && !d.instance->lightMapMultiply ? 1.0f : 0.0f;
        }
        // A floor's or wall's normal map, against its light map's incidence map. A rug's isn't used.
        const int k = d.instance->object == 0 ? d.instance->incidenceMap : -1;
        const bool surfaceBumps = s.bumpMapping_ && s.materialDetailBumps_ && s.floorAndWallNormalMapping_;
        if (surfaceBumps && m && m->normalMap >= 0 && q.hasImage(m->normalMap) && k >= 0 && q.hasImage(k) && !d.instance->lightMapMultiply) {
            normalMap = m->normalMap;
            incidence = {TextureRef::Kind::Image, k};
            fu.lightMap[3] = 1;
        }
    }
    // A lot skirt: the lamps' light around the lot, added to its light.
    if (const int i = d.instance->lightMap; d.instance->part == scene::Part::Skirt && d.instance->skirtLampGain > 0 && i >= 0 && q.hasImage(i)) {
        lightMap = {TextureRef::Kind::Image, i};
        if (q.hasFadeFrom(i)) {
            lightMapFrom = TextureRef{TextureRef::Kind::FadeFrom, i};
            fu.lightMapFade = q.lightMapFade();
        }
        for (std::size_t r = 0; r < 2; ++r) {
            std::copy(d.instance->skirtLampMap[r].begin(), d.instance->skirtLampMap[r].end(), fu.skirtLamps[r]);
        }
        fu.skirtLamps[2][0] = d.instance->skirtLampGain;
        // It takes the projected shadows of the ground storey, as the lot's terrain does.
        fu.shadowReceiver[0] = 1;
        fu.shadowReceiver[1] = static_cast<float>(s.shadows_.groundLevel);
        fu.shadowReceiver[2] = 1;
        if (s.streetShadow_ >= 0 && q.hasImage(s.streetShadow_)) {
            incidence = {TextureRef::Kind::Image, s.streetShadow_};
            for (std::size_t r = 0; r < 2; ++r) {
                std::copy(s.streetShadowRows_[r].begin(), s.streetShadowRows_[r].end(), fu.streetShadow[r]);
            }
            fu.skirtLamps[2][1] = 1;
        }
    }
    fu.pixelLightCount = static_cast<float>(vu.frame.pixelLights[0]);
    fu.normalMapped = normalMap >= 0 ? 1.0f : 0.0f;
    fu.simLighting = m && m->simLighting && lighting && d.instance->part == scene::Part::Object && vu.frame.thumbnail[3] <= 0 ? 1.0f : 0.0f;
    fu.skinLight[0] = s.softSkinLight_ && fu.simLighting > 0.5f && m->skin != scene::SkinCover::None ? 1.0f : 0.0f;
    fu.skinLight[1] = m && m->skin == scene::SkinCover::ByAlpha ? 1.0f : 0.0f;
    fu.skinLight[2] = d.instance->alienSkin ? 1.0f : 0.0f;
    for (int k = 0; k < static_cast<int>(vu.frame.pixelLights[0]); ++k) {
        const auto& lightColor = vu.frame.lightColors[static_cast<int>(vu.frame.pixelLights[k + 1])];
        std::copy(lightColor, lightColor + 4, fu.pixelLightColors[k]);
        const int light = static_cast<int>(vu.frame.pixelLights[k + 1]);
        fu.pixelLightColors[k][3] = vu.frame.lightDirections[light][3] > 0 ? 0.0f : vu.frame.lightPositions[light][3];
    }
    if (sunShades(s, d)) {
        std::copy(s.shadows_.sunLight->begin(), s.shadows_.sunLight->end(), fu.sunSplit);
        fu.sunSplit[3] = 1;
        // A thing in a room takes the sun that comes in at the windows.
        const auto isSun = [](const scene::ObjectLighting::Light& light) { return light.sun && !light.point; };
        if (lighting && s.objectLighting_ && d.instance->part == scene::Part::Object && lighting->thumbnailScale <= 0 &&
            std::none_of(lighting->lights.begin(), lighting->lights.end(), isSun)) {
            fu.sunSplit[0] = fu.sunSplit[1] = fu.sunSplit[2] = 0;
            for (const auto& light : s.objectLighting_->lights) {
                for (std::size_t k = 0; isSun(light) && k < 3; ++k) {
                    fu.sunSplit[k] += light.color[k];
                }
            }
            fu.sunSplit[3] = 3;
        }
    } else if (s.sunSeen_ && s.shadows_.sunLight && d.instance->neighborHouse && fu.lightMap[2] > 0.5f) {
        // A neighbor's ground has the neighbor's own shadows in its light map.
        std::copy(s.shadows_.sunLight->begin(), s.shadows_.sunLight->end(), fu.sunSplit);
        fu.sunSplit[3] = 2;
    }
    const auto lampBits = shadowLampBits(s, d, fu, lighting);
    fu.skinLight[3] = lampBits[0];
    fu.wallMask[2] = lampBits[1];
    fu.wallMask[3] = lampBits[2];
    if (lampBits[2] > 1 && lampBits[2] < 2) {
        fu.skinLight[1] = -lampBits[3];
        fu.skinLight[2] = -lampBits[4];
    }
    if (const int k = d.instance->incidenceMap; fu.skinLight[3] < 0 && k >= 0 && q.hasImage(k)) {
        incidence = {TextureRef::Kind::Image, k};
    }
    if (m && (m->emissive[0] > 0 || m->emissive[1] > 0 || m->emissive[2] > 0)) {
        std::copy(m->emissive.begin(), m->emissive.end(), fu.emissive);
        fu.emissive[3] = 1;
    }
    const TextureCoordinates shown = showTexture(m, s.lotTime_);
    std::copy(std::begin(shown.tile), std::end(shown.tile), fu.uvTile);
    fu.cameraUp[3] = shown.cross[0];
    fu.cameraForward[3] = shown.cross[1];
    // The ground on and around a lot changes with the neighborhood's (see setTerrainTiles), all of it
    // alike, so the lot meets the ground around it without a line.
    if (s.terrainTiles_ > 0 && d.instance &&
        (d.instance->skirtSand != 0 || (m && m->terrain) ||
         (d.instance->part == scene::Part::Skirt && !d.instance->skirtRoad && !(m && m->skirtSea)))) {
        fu.uvTile[0] = fu.uvTile[1] = scene::PaintedTerrain::kTextureRepeat / s.terrainTiles_;
        fu.terrainTexture[3] = 1;
    }
    if (m && m->textureUse == scene::Material::TextureUse::AlphaByFacing) {
        const auto forward = cameraAxes(*f.camera).forward;
        std::copy(forward.begin(), forward.end(), fu.cameraForward);
    }
    // The environment cube, black for materials without one so the binding rarely changes. A shape
    // colour turns reflections off, as the game's material scripts do.
    TextureRef cube{TextureRef::Kind::BlackCube, 0};
    if (m && m->envCube >= 0 && q.hasEnvCube(m->envCube) && !(d.instance->shapeColor && m->takesShapeColor)) {
        cube = {TextureRef::Kind::EnvCube, m->envCube};
        std::copy(m->envCubeCoef.begin(), m->envCubeCoef.end(), fu.envCube);
        if (lighting && m->envCubeTakesLight) {
            for (std::size_t i = 0; i < 3; ++i) {
                fu.envCube[i] *= lighting->textureLight[i];
            }
        }
        fu.envCube[3] = 1;
        if (m->envCubeLocked) {
            const auto [right, up, forward] = cameraAxes(*f.camera);
            std::copy(right.begin(), right.end(), fu.cameraRight);
            std::copy(up.begin(), up.end(), fu.cameraUp);
            std::copy(forward.begin(), forward.end(), fu.cameraForward);
            fu.cameraRight[3] = 1;
        }
    }
    const TextureRef normal = normalMap >= 0 ? TextureRef{TextureRef::Kind::Image, normalMap} : TextureRef{};
    TextureRef mask{TextureRef::Kind::White, 0};
    if (m && m->mask >= 0 && q.hasImage(m->mask)) {
        mask = {TextureRef::Kind::Image, m->mask};
        fu.wallMask[0] = 1;
        fu.wallMask[1] = m->maskMirrored ? 1.0f : 0.0f;
    }
    fu.underwaterShade[0] = m && m->partlyUnderwater ? 1.0f : 0.0f;
    fu.underwaterShade[1] = m && m->seaDepthOverlay ? 0.0f : 1.0f;
    fu.underwaterShade[2] =
        d.instance && (d.instance->part == scene::Part::Skirt || d.instance->skirtSand != 0 || d.instance->name == "terrain") ? 1.0f : 0.0f;
    TextureRef detail{TextureRef::Kind::White, 0};
    // A highlighted tile takes its selection texture where terrain takes its detail texture.
    bool highlighted = false;
    if (const auto& h = s.tileHighlight_; h && d.instance && h->image >= 0 && q.hasImage(h->image)) {
        const bool floor = h->kind == TileHighlight::Kind::Floor && d.instance->part == scene::Part::Floor && d.instance->level == h->level &&
                           d.instance->underside == scene::Underside::None;
        const bool wall = h->kind == TileHighlight::Kind::Wall && static_cast<std::size_t>(d.instance - s.instances_.data()) == h->instance;
        if (floor || wall) {
            highlighted = true;
            detail = {TextureRef::Kind::Image, h->image};
            fu.highlight[0] = floor ? 1.0f : 2.0f;
            fu.highlight[1] = h->grey;
            std::copy(h->toTile.begin(), h->toTile.begin() + 4, fu.highlightToTile[0]);
            std::copy(h->toTile.begin() + 4, h->toTile.end(), fu.highlightToTile[1]);
        }
    }
    if (m && m->terrain && !highlighted) {
        fu.terrainTexture[0] = 1;
        if (m->detail >= 0 && q.hasImage(m->detail)) {
            detail = {TextureRef::Kind::Image, m->detail};
            fu.terrainTexture[1] = 1;
            fu.terrainTexture[2] = m->detailRepeats;
        }
    }
    u.samplers = {{{texture, m && m->clamp ? SamplerKind::Clamped : SamplerKind::Repeat},
                   {lightMap, SamplerKind::Clamped},
                   {normal, SamplerKind::Repeat},
                   {incidence, SamplerKind::Clamped},
                   {lightMapFrom ? *lightMapFrom : lightMap, SamplerKind::Clamped},
                   {cube, SamplerKind::Clamped},
                   {mask, SamplerKind::Clamped},
                   {detail, highlighted ? SamplerKind::Clamped : SamplerKind::Repeat}}};
    if (m && m->cel && f.camera) {
        setCelShade(q, u, f, d, *m->cel);
    }
    setSnow(s, q, u, d);
}

// Snow's pictures go where the normal map and the wall mask go, which the surfaces it lies on have none
// of. Deep snow is lit by the outdoors' first light and its ambient light, on a lot by that light's red alone.
void FramePlan::setSnow(const RendererState& s, const ResourceQuery& q, DrawUniforms& u, const Draw& d) {
    using Kind = scene::SnowCover::Kind;
    const scene::SnowCover& snow = d.instance->snow;
    if (snow.kind == Kind::None || !q.hasImage(snow.images[0]) || !q.hasImage(snow.images[1])) {
        return;
    }
    if (snow.kind == Kind::Roof && (d.material == nullptr || !d.material->roofLight)) {
        return;
    }
    if (snow.kind == Kind::Object && (d.material == nullptr || !d.material->takesSnow)) {
        return;
    }
    const bool aroundLot = d.instance->part == scene::Part::Skirt || snow.landLight, deep = snow.kind == Kind::Deep || snow.kind == Kind::DeepRoof;
    FragmentUniforms& fu = u.fragment;
    if (snow.kind == Kind::Object) {
        u.samplers[7] = {{TextureRef::Kind::Image, snow.images[0]}, SamplerKind::Repeat};  // an object may have a normal map
    } else {
        u.samplers[2] = {{TextureRef::Kind::Image, snow.images[0]}, SamplerKind::Repeat};
        u.samplers[6] = {{TextureRef::Kind::Image, snow.images[1]}, SamplerKind::Repeat};
    }
    fu.snow[0] = static_cast<float>(snow.kind);
    fu.snow[1] = snow.night ? 1.0f : 0.0f;
    fu.snow[2] = snow.firstOnly ? 0.0f : 1.0f;
    fu.snow[3] = snow.landLight ? 1.0f : 0.0f;
    // The thin layer gets finer with the ground under it (see setTerrainTiles), and as its pictures span
    // about twice as many tiles as the ground's, by the same step twice. Hail keeps the size of
    // its stones, and deep snow its bumps, which blur away from afar when they are any smaller.
    constexpr float kHailTiles = 4;
    const bool thin = snow.kind == Kind::Over || snow.kind == Kind::Road || snow.kind == Kind::Alone;
    const bool finer = s.terrainTiles_ > 0 && thin && snow.tiles[0] > kHailTiles;
    const float step = finer ? scene::PaintedTerrain::kTextureRepeat / s.terrainTiles_ : 1.0f;
    for (std::size_t i = 0; i < 2; ++i) {
        fu.snowRepeat[i] = step * step / std::max(snow.tiles[i], 0.01f);
    }
    fu.snowRepeat[2] = finer ? 1.0f : 0.0f;
    if (snow.kind == Kind::Deep && snow.byCursor != scene::SnowCover::ByCursor::Whole && s.snowCursor_) {
        std::ranges::copy(*s.snowCursor_, fu.snowRepeat);
        fu.snowRepeat[3] = snow.byCursor == scene::SnowCover::ByCursor::SeeThrough ? 2.0f : 1.0f;
    }
    // An object's snow counts it as night when its own ambient light is low.
    constexpr float kNightAmbient = 0.3f;
    const bool night = snow.kind == Kind::Object ? u.vertex.frame.ambient[0] < kNightAmbient : snow.night;
    std::ranges::copy(scene::snowTint(snow.kind, night, snow.neighborhood), fu.snowTint);
    fu.snowTint[3] = scene::snowLeastSun(snow.kind, night);
    if (snow.kind == Kind::Object) {
        // Lit by the object's own ambient light and the red of its first light.
        const VertexUniforms& vu = u.vertex.frame;
        std::copy_n(vu.ambient, 3, fu.snowAmbient);
        fu.snowAmbient[3] = vu.lightColors[0][0];
        std::copy_n(vu.lightDirections[0], 3, fu.sunDirection);
        return;
    }
    if (!s.objectLighting_) {
        return;
    }
    const auto& light = *s.objectLighting_;
    for (std::size_t i = 0; i < 3; ++i) {
        fu.snowAmbient[i] = snow.kind == Kind::Roof ? light.ambient[i] / 4 : light.ambient[aroundLot ? i : 0];
        if (deep && !light.lights.empty()) {
            fu.sunDirection[i] = light.lights[0].direction[i];
        }
    }
    // Ice crystals glint, most of all in deep snow. Hail doesn't.
    const bool hail = thin && snow.tiles[0] <= kHailTiles;
    if (s.snowShimmer_ && !hail && !light.lights.empty()) {
        constexpr float kDeepShimmer = 0.7f, kThinShimmer = 0.4f;
        std::copy_n(light.lights[0].direction.begin(), 3, fu.shimmer);
        fu.shimmer[3] = deep ? kDeepShimmer : kThinShimmer;
        std::copy_n(u.vertex.frame.eye, 3, fu.shimmerEye);
    }
}

// The ramps go where the normal map, the incidence map and the wall mask go (see celShaded in
// scene.frag.hlsl). The light is fixed to the camera: its direction is given along the camera's
// right, forward and up, as the game's camera space runs.
void FramePlan::setCelShade(const ResourceQuery& q, DrawUniforms& u, const FrameView& f, const Draw& d, const scene::CelShade& cel) {
    const auto ramp = [&](int image) {
        return image >= 0 && q.hasImage(image) ? TextureRef{TextureRef::Kind::Image, image} : TextureRef{TextureRef::Kind::White, 0};
    };
    const SamplerKind smooth = cel.rampSmoothFar ? SamplerKind::Smooth : SamplerKind::SmoothNear;
    u.samplers[2] = {ramp(cel.ramp), cel.rampSmooth ? smooth : cel.rampSmoothFar ? SamplerKind::SmoothFar : SamplerKind::Point};
    u.samplers[3] = {ramp(cel.edgeRamp), SamplerKind::Point};
    u.samplers[6] = {ramp(cel.specularRamp), SamplerKind::Smooth};
    FragmentUniforms& fu = u.fragment;
    fu.cel[0] = 1;
    fu.cel[1] = cel.edgeRamp < 0 ? 0.0f : cel.edgeInverted ? 2.0f : 1.0f;
    fu.cel[2] = cel.specularRamp >= 0 ? 1.0f : 0.0f;
    fu.cel[3] = cel.rowFromAlpha && d.primitive->vertexColors ? 1.0f : 0.0f;
    VertexUniforms& v = u.vertex.frame;
    v.cel[0] = 1;
    v.cel[1] = cel.edgeOffset;
    v.cel[2] = cel.edgeLightDamping;
    v.cel[3] = cel.shininess;
    const auto [right, up, forward] = cameraAxes(*f.camera);
    const auto& l = cel.lightDirection;
    for (std::size_t i = 0; i < 3; ++i) {
        v.celLight[i] = right[i] * l[0] + forward[i] * l[1] + up[i] * l[2];
        v.celHalf[i] = right[i] + forward[i] + up[i];
    }
    v.celLight[3] = cel.outlineWidth;
}

// The game pushes the outline 0.005 farther in its depth, whose near plane is at 0.126. Here depth
// runs the other way from a near plane of its own, so the push is scaled to move the outline by the
// same distance.
void FramePlan::makeCelOutline(DrawUniforms& u, const scene::CelShade& cel, float nearZ) {
    constexpr float kGamePush = 0.005f, kGameNear = 0.126f;
    u.vertex.frame.cel[0] = 2;
    u.vertex.frame.cel[1] = kGamePush * nearZ / kGameNear;
    u.fragment.cel[0] = 2;
    std::copy(cel.outlineColor.begin(), cel.outlineColor.end(), u.fragment.color);
}

bool FramePlan::atNight(const RendererState& s) {
    return s.objectLighting_ && s.objectLighting_->night;
}

bool FramePlan::shownNow(const RendererState& s, const scene::Material& m) {
    return m.shown == scene::Material::Shown::Always || (m.shown == scene::Material::Shown::AtNight) == atNight(s);
}

std::vector<std::vector<Draw>> FramePlan::shadowCasters(const RendererState& s, const ResourceQuery& q) {
    std::vector<std::vector<Draw>> out;
    const auto& meshes = q.meshes();
    for (const auto& caster : s.shadows_.casters) {
        if (out.size() == kMaxShadowCasters) {
            break;
        }
        auto& draws = out.emplace_back();
        for (const std::size_t i : caster.instances) {
            if (i >= s.instances_.size() || (i < s.visible_.size() && !s.visible_[i])) {
                continue;
            }
            const auto& instance = s.instances_[i];
            if (instance.mesh < 0 || static_cast<std::size_t>(instance.mesh) >= meshes.size()) {
                continue;
            }
            const bool jointed = i < s.jointBase_.size() && s.jointBase_[i] >= 0;
            for (const auto& p : meshes[static_cast<std::size_t>(instance.mesh)].primitives) {
                if (p.skinned ? !jointed || !q.skinReady(p.buffers) : !caster.objectCamera) {
                    continue;
                }
                if (p.shadowGroup) {
                    continue;
                }
                if (i < s.instanceMaterials_.size() && p.source < s.instanceMaterials_[i].size() &&
                    s.instanceMaterials_[i][p.source] == scene::kHiddenMaterial) {
                    continue;
                }
                draws.push_back({&p, &instance, nullptr, 0, 0, 1});
            }
        }
    }
    return out;
}

namespace {

std::array<float, 16> shadowCamera(const Shadows& shadows, const ShadowCaster& c) {
    return c.objectCamera ? *c.objectCamera
           : c.indoor     ? scene::simshadows::indoorCamera(c.root, c.forward)
                          : scene::simshadows::camera(shadows.toSun, c.root);
}

} // namespace

SkinnedUniforms FramePlan::shadowCasterUniforms(const RendererState& s, const Draw& d, std::size_t caster) {
    SkinnedUniforms u{};
    const auto& c = s.shadows_.casters[caster];
    const auto camera = shadowCamera(s.shadows_, c);
    std::copy(camera.begin(), camera.end(), u.frame.viewProjection);
    const auto& t = d.instance->transform.m;
    const float model[16] = {t[0], t[1], t[2], t[3], t[4], t[5], t[6], t[7], t[8], t[9], t[10], t[11], 0, 0, 0, 1};
    std::copy(std::begin(model), std::end(model), u.frame.model);
    if (d.primitive->skinned) {
        u.jointBase = static_cast<std::uint32_t>(s.jointBase_[static_cast<std::size_t>(d.instance - s.instances_.data())]);
        u.morphRow = s.morphRow(static_cast<std::size_t>(d.instance - s.instances_.data()));
    }
    return u;
}

ShadowUniforms FramePlan::shadowUniforms(const RendererState& s, std::size_t casters) {
    ShadowUniforms u{};
    casters = std::min({casters, s.shadows_.casters.size(), kMaxShadowCasters});
    const std::size_t grounds = std::min(s.neighborGrounds_.size(), kMaxNeighborGrounds);
    for (std::size_t i = 0; i < grounds; ++i) {
        std::copy(s.neighborGrounds_[i].begin(), s.neighborGrounds_[i].end(), u.neighborGround[i]);
    }
    u.neighborGrounds[0] = static_cast<float>(grounds);
    for (std::size_t i = 0; i < casters; ++i) {
        const auto& caster = s.shadows_.casters[i];
        const auto camera = caster.indoor ? scene::simshadows::indoorQuad(caster.root, caster.forward) : shadowCamera(s.shadows_, caster);
        std::copy(camera.begin(), camera.end(), u.cameras[i]);
        u.casters[i][0] = static_cast<float>(i % kShadowTilesAcross) / kShadowTilesAcross;
        u.casters[i][1] = static_cast<float>(i / kShadowTilesAcross) / kShadowTilesAcross;
        // The sun's view holds the Sims outdoors, so no surface is on their pictures' level.
        constexpr float kNoLevel = -1000;
        u.casters[i][2] = s.sunSeen_ && !caster.indoor ? kNoLevel : static_cast<float>(caster.level);
        u.casters[i][3] = caster.indoor ? 1.0f : 0.0f;
    }
    std::copy(s.shadows_.shade.begin(), s.shadows_.shade.end(), u.shade);
    u.shade[3] = static_cast<float>(casters);
    return u;
}

std::array<std::array<float, 4>, 25> FramePlan::outdoorBlurWeights() {
    constexpr int r = scene::simshadows::kOutdoorBlur;
    static_assert(r == 2, "the object blur shader takes 5 x 5 taps");
    std::array<std::array<float, 4>, 25> w{};
    for (int across = -r; across <= r; ++across) {
        for (int up = -r; up <= r; ++up) {
            w[static_cast<std::size_t>((across + r) * (2 * r + 1) + up + r)][0] = static_cast<float>(scene::simshadows::blurWeight(across, up, r)) / 255;
        }
    }
    return w;
}

ShadowBlurUniforms FramePlan::shadowBlurUniforms(const RendererState& s) {
    constexpr int kReach = 3;
    static_assert(scene::simshadows::kOutdoorBlur <= kReach && scene::simshadows::kIndoorBlur == kReach, "the blur shader takes 7 x 7 taps");
    ShadowBlurUniforms u{};
    const int radii[2] = {scene::simshadows::kOutdoorBlur, scene::simshadows::kIndoorBlur};
    for (int k = 0; k < 2; ++k) {
        for (int across = -kReach; across <= kReach; ++across) {
            for (int up = -kReach; up <= kReach; ++up) {
                u.weights[k][(across + kReach) * 7 + up + kReach][0] = static_cast<float>(scene::simshadows::blurWeight(across, up, radii[k])) / 255;
            }
        }
    }
    const std::size_t casters = std::min(s.shadows_.casters.size(), kMaxShadowCasters);
    for (std::size_t i = 0; i < casters; ++i) {
        u.indoor[i][0] = s.shadows_.casters[i].indoor ? 1.0f : 0.0f;
    }
    return u;
}

PoolUniforms FramePlan::poolUniformsFor(const RendererState& s, const FrameView& f, const Draw& d) {
    PoolUniforms u{};
    std::copy(f.viewProjection.m.begin(), f.viewProjection.m.end(), u.viewProjection);
    const auto& t = d.instance->transform.m;
    const float model[16] = {t[0], t[1], t[2], t[3], t[4], t[5], t[6], t[7], t[8], t[9], t[10], t[11], 0, 0, 0, 1};
    std::copy(std::begin(model), std::end(model), u.model);
    std::copy(f.camera->eye.begin(), f.camera->eye.end(), u.eye);
    // The normal is tilted by repeats times height.
    const float waveX[4] = {kPoolRepeatX, 0, kPoolWaveHeight, kPoolWaveSpeed}, waveY[4] = {0, kPoolRepeatY, kPoolWaveHeight, kPoolWaveSpeed};
    std::copy(std::begin(waveX), std::end(waveX), u.waveX);
    std::copy(std::begin(waveY), std::end(waveY), u.waveY);
    u.waveNormal[0] = -kPoolRepeatX * kPoolWaveHeight;
    u.waveNormal[1] = -kPoolRepeatY * kPoolWaveHeight;
    // The highlight comes from the draw's first light, the sun outdoors.
    if (s.objectLighting_ && !s.objectLighting_->lights.empty()) {
        const auto& sun = s.objectLighting_->lights.front();
        std::copy(sun.direction.begin(), sun.direction.end(), u.light);
        std::copy(sun.color.begin(), sun.color.end(), u.lightColor);
        u.lightColor[3] = 1;
    }
    const float night = d.instance->poolNight;
    u.night[0] = u.night[1] = u.night[2] = night;
    u.night[3] = 1;
    u.time[0] = s.time_;
    // The game builds the water 2.75 lower in its own frame than it shows it.
    u.time[1] = -2.75f;
    if (d.material) {
        std::copy(d.material->color.begin(), d.material->color.end(), u.tint);
    }
    return u;
}

PondUniforms FramePlan::pondUniformsFor(const RendererState& s, const FrameView& f, const Draw& d) {
    PondUniforms u{};
    std::copy(f.viewProjection.m.begin(), f.viewProjection.m.end(), u.viewProjection);
    const auto& t = d.instance->transform.m;
    const float model[16] = {t[0], t[1], t[2], t[3], t[4], t[5], t[6], t[7], t[8], t[9], t[10], t[11], 0, 0, 0, 1};
    std::copy(std::begin(model), std::end(model), u.model);
    std::copy(f.camera->eye.begin(), f.camera->eye.end(), u.eye);
    const auto light = s.objectLighting_ ? s.objectLighting_->textureLight : std::array<float, 3>{1, 1, 1};
    std::copy(light.begin(), light.end(), u.light);
    u.light[3] = 1;
    // The waterOnTerrain material: the ripple images slide along u in a sine 0.04 times a second
    // and repeat every 4 tiles ($waterbumpMapScale).
    constexpr float kCyclesPerSecond = 0.04f, kTilesPerRepeat = 4;
    u.ripple[0] = static_cast<float>(s.time_);
    u.ripple[1] = 2 * 3.14159265f * kCyclesPerSecond;
    u.ripple[2] = 1 / kTilesPerRepeat;
    u.ripple[3] = d.material && d.material->pondIce ? 1.0f : 0.0f;
    std::ranges::copy(content::realisticNightColor({1, 1, 1}), u.moonlight);
    u.moonlight[3] = s.objectLighting_ ? s.objectLighting_->moonlitWater : 0.0f;
    return u;
}

const Draw* FramePlan::poolWater(const std::vector<Draw>& blended) {
    // The lot's own pool sets the mirror, and a neighbor's real house only without one.
    const Draw* found = nullptr;
    for (const auto& d : blended) {
        if (d.material && d.material->poolSurface && d.primitive->hasBox) {
            if (!d.instance->neighborHouse) {
                return &d;
            }
            found = found ? found : &d;
        }
    }
    return found;
}

SeaUniforms FramePlan::seaUniformsFor(const RendererState& s, const FrameView& f, const Draw& d) {
    SeaUniforms u{};
    std::copy(f.viewProjection.m.begin(), f.viewProjection.m.end(), u.viewProjection);
    const auto& t = d.instance->transform.m;
    const float model[16] = {t[0], t[1], t[2], t[3], t[4], t[5], t[6], t[7], t[8], t[9], t[10], t[11], 0, 0, 0, 1};
    std::copy(std::begin(model), std::end(model), u.model);
    std::copy(f.camera->eye.begin(), f.camera->eye.end(), u.eye);
    u.time[0] = s.time_;
    // The lotSkirtSea material's waterTint by day and at night.
    constexpr std::array<float, 3> kDay{-0.3f, 0.1f, 0.1f}, kNight{-0.3f, -0.2f, -0.1f};
    const auto& tint = d.instance->seaNight ? kNight : kDay;
    std::copy(tint.begin(), tint.end(), u.tint);
    u.scale[0] = u.scale[1] = u.scale[2] = 1;
    return u;
}

const Draw* FramePlan::skirtSea(const std::vector<Draw>& blended) {
    // Lot ponds share the pool-style sea's material but have no caustics box. The list is sorted by
    // distance, so the first could be a pond as the camera moves.
    const Draw* found = nullptr;
    for (const auto& d : blended) {
        if (d.material && d.material->skirtSea && d.primitive->hasBox) {
            if (d.instance->poolWater) {
                return &d;
            }
            found = found ? found : &d;
        }
    }
    return found;
}

void FramePlan::poolCasters(const RendererState& s, const ResourceQuery& q, const Mat4& clip, std::vector<Draw>& out) {
    const auto& meshes = q.meshes();
    for (std::size_t i = 0; i < s.instances_.size(); ++i) {
        const auto& instance = s.instances_[i];
        const bool object = instance.part == scene::Part::Object || instance.shadesPool;
        if (instance.mesh < 0 || static_cast<std::size_t>(instance.mesh) >= meshes.size() ||
            (!object && !instance.neighborHouse && instance.part != scene::Part::Floor && instance.part != scene::Part::Wall)) {
            continue;
        }
        Mat4 model;
        std::copy_n(instance.transform.m.begin(), 12, model.m.begin());
        const Mat4 toClip = clip * model;
        for (const auto& p : meshes[static_cast<std::size_t>(instance.mesh)].primitives) {
            int material = p.material;
            if (i < s.instanceMaterials_.size() && p.source < s.instanceMaterials_[i].size()) {
                material = s.instanceMaterials_[i][p.source];
            }
            if (material == scene::kHiddenMaterial || p.shadowGroup) {
                continue;
            }
            const scene::Material* m = material >= 0 && static_cast<std::size_t>(material) < s.materials_.size()
                                           ? &s.materials_[static_cast<std::size_t>(material)]
                                           : nullptr;
            if (m && !shownNow(s, *m)) {
                continue;
            }
            // Of floors and walls only the pool's own, and nothing see-through.
            if ((!object && (!m || m->caustics == 0)) || (m && (m->alpha == scene::AlphaMode::Blend || m->alpha == scene::AlphaMode::Add ||
                                                                 m->alpha == scene::AlphaMode::Sum || m->poolSurface))) {
                continue;
            }
            if (p.skinned && (i >= s.jointBase_.size() || s.jointBase_[i] < 0 || !q.skinReady(p.buffers))) {
                continue;
            }
            if (p.hasBox && !p.skinned && boxOutside(toClip, p.low, p.high)) {
                continue;
            }
            out.push_back({&p, &instance, m, 0, 0, 1});
        }
    }
}

std::optional<SunView> sunView(std::span<const Vec3> points, const Vec3& toSun, float margin) {
    const float length2 = dot(toSun, toSun);
    if (points.empty() || !std::isfinite(length2) || length2 < 1e-8f) {
        return std::nullopt;
    }
    SunView out;
    out.toSun = normalize(toSun);
    const Vec3 forward = scale(out.toSun, -1);
    Vec3 right = cross(forward, {0, 0, 1});
    right = dot(right, right) > 1e-8f ? normalize(right) : Vec3{1, 0, 0};
    const Vec3 up = cross(right, forward);
    const Vec3 axes[3] = {right, up, forward};
    Vec3 low{}, high{};
    for (std::size_t a = 0; a < 3; ++a) {
        low[a] = std::numeric_limits<float>::max();
        high[a] = std::numeric_limits<float>::lowest();
        for (const Vec3& p : points) {
            const float at = dot(axes[a], p);
            if (!std::isfinite(at)) {
                return std::nullopt;
            }
            low[a] = std::min(low[a], at);
            high[a] = std::max(high[a], at);
        }
        low[a] -= margin;
        high[a] += margin;
    }
    const float side = std::max(high[0] - low[0], high[1] - low[1]);
    const float depth = high[2] - low[2];
    out.texel = side / kSunMap;
    for (std::size_t c = 0; c < 3; ++c) {
        out.clip.m[c] = 2 / side * right[c];
        out.clip.m[4 + c] = 2 / side * up[c];
        out.clip.m[8 + c] = forward[c] / depth;
        out.texture.m[c] = right[c] / side;
        out.texture.m[4 + c] = -up[c] / side;
        out.texture.m[8 + c] = forward[c] / depth;
    }
    out.clip.m[3] = -(low[0] + high[0]) / side;
    out.clip.m[7] = -(low[1] + high[1]) / side;
    out.clip.m[11] = out.texture.m[11] = -low[2] / depth;
    out.texture.m[3] = 0.5f - (low[0] + high[0]) / 2 / side;
    out.texture.m[7] = 0.5f + (low[1] + high[1]) / 2 / side;
    out.clip.m[15] = out.texture.m[15] = 1;
    return out;
}

std::optional<SunView> FramePlan::lotSunView(const RendererState& s, const ResourceQuery& q) {
    if (!s.shadows_.sunLight) {
        return std::nullopt;
    }
    thread_local std::vector<Vec3> points;
    points.clear();
    const auto& meshes = q.meshes();
    for (const auto& instance : s.instances_) {
        const bool built = (instance.lightMap >= 0 && instance.part != scene::Part::Skirt) || instance.part == scene::Part::Roof;
        if (!built || instance.neighborHouse || instance.mesh < 0 || static_cast<std::size_t>(instance.mesh) >= meshes.size()) {
            continue;
        }
        for (const auto& p : meshes[static_cast<std::size_t>(instance.mesh)].primitives) {
            for (int c = 0; p.hasBox && c < 8; ++c) {
                float at[3] = {c & 1 ? p.high[0] : p.low[0], c & 2 ? p.high[1] : p.low[1], c & 4 ? p.high[2] : p.low[2]};
                instance.transform.apply(at, true);
                points.push_back({at[0], at[1], at[2]});
            }
        }
    }
    // Shadows go on this far past the lot, in tiles.
    constexpr float kMargin = 12;
    return sunView(points, s.shadows_.toSun, kMargin);
}

template <typename Take>
void FramePlan::eachCaster(const RendererState& s, const ResourceQuery& q, const Take& take) {
    const auto& meshes = q.meshes();
    for (std::size_t i = 0; i < s.instances_.size() && i < s.sunCasters_.size(); ++i) {
        const auto& instance = s.instances_[i];
        if (!s.sunCasters_[i] || instance.mesh < 0 || static_cast<std::size_t>(instance.mesh) >= meshes.size() ||
            instance.part == scene::Part::Skirt || (instance.part == scene::Part::Other && instance.object == 0)) {
            continue;
        }
        for (const auto& p : meshes[static_cast<std::size_t>(instance.mesh)].primitives) {
            int material = p.material;
            if (i < s.instanceMaterials_.size() && p.source < s.instanceMaterials_[i].size()) {
                material = s.instanceMaterials_[i][p.source];
            }
            if (material == scene::kHiddenMaterial || p.shadowGroup) {
                continue;
            }
            const scene::Material* m = material >= 0 && static_cast<std::size_t>(material) < s.materials_.size()
                                           ? &s.materials_[static_cast<std::size_t>(material)]
                                           : nullptr;
            const bool solid = !m || m->alpha == scene::AlphaMode::Opaque || m->alpha == scene::AlphaMode::Mask || m->blendedHair;
            if (!solid || (m && (!shownNow(s, *m) || m->poolSurface || m->wireframe)) ||
                (p.skinned && (i >= s.jointBase_.size() || s.jointBase_[i] < 0 || !q.skinReady(p.buffers)))) {
                continue;
            }
            take(i, Draw{&p, &instance, m, 0, 0, 1});
        }
    }
}

void FramePlan::sunCasters(const RendererState& s, const ResourceQuery& q, const Mat4& clip, std::vector<Draw>& out) {
    // The sun's view keeps what stands nearer the sun than its near side, so only its other sides leave things out.
    Mat4 flat = clip;
    flat.m[8] = flat.m[9] = flat.m[10] = 0;
    flat.m[11] = 0.5f;
    const scene::Instance* last = nullptr;
    Mat4 toClip;
    eachCaster(s, q, [&](std::size_t, const Draw& d) {
        if (d.instance != last) {
            last = d.instance;
            Mat4 model;
            std::copy_n(last->transform.m.begin(), 12, model.m.begin());
            toClip = flat * model;
        }
        if (d.primitive->skinned || !d.primitive->hasBox || !boxOutside(toClip, d.primitive->low, d.primitive->high)) {
            out.push_back(d);
        }
    });
}

void FramePlan::lampCasters(const RendererState& s, const ResourceQuery& q, std::vector<LampCaster>& out) {
    constexpr float kEverywhere = 1e6f;
    thread_local std::vector<int> windowWalls, doorWalls;
    windowWalls.clear();
    doorWalls.clear();
    for (const auto& instance : s.instances_) {
        if (isOpening(instance)) {
            auto& walls = instance.objectType == kWindow ? windowWalls : doorWalls;
            walls.insert(walls.end(), instance.walls.begin(), instance.walls.end());
        }
    }
    std::sort(windowWalls.begin(), windowWalls.end());
    std::sort(doorWalls.begin(), doorWalls.end());
    const auto holds = [](const std::vector<int>& walls, const scene::Instance& instance) {
        return instance.part == scene::Part::Wall &&
               std::any_of(instance.walls.begin(), instance.walls.end(), [&](int wall) { return std::binary_search(walls.begin(), walls.end(), wall); });
    };
    eachCaster(s, q, [&](std::size_t i, const Draw& d) {
        const auto& p = *d.primitive;
        LampCaster caster{d, {-kEverywhere, -kEverywhere, -kEverywhere}, {kEverywhere, kEverywhere, kEverywhere}, false, false};
        if (p.skinned) {
            if (i < s.skinBoxes_.size() && s.skinBoxes_[i].valid) {
                caster.low = s.skinBoxes_[i].low;
                caster.high = s.skinBoxes_[i].high;
            }
        } else if (p.hasBox) {
            const auto& m = d.instance->transform.m;
            for (std::size_t row = 0; row < 3; ++row) {
                caster.low[row] = caster.high[row] = m[row * 4 + 3];
                for (std::size_t k = 0; k < 3; ++k) {
                    const float a = m[row * 4 + k] * p.low[k], b = m[row * 4 + k] * p.high[k];
                    caster.low[row] += std::min(a, b);
                    caster.high[row] += std::max(a, b);
                }
            }
        }
        const auto& instance = *d.instance;
        caster.building = !instance.halfWall && (instance.part != scene::Part::Object || isOpening(instance));
        const auto& side = instance.outdoorSide;
        const auto& place = instance.transform.m;
        caster.outdoorSide = {place[0] * side[0] + place[1] * side[1], place[4] * side[0] + place[5] * side[1], 0};
        caster.outdoorSide[2] = side[2] + caster.outdoorSide[0] * place[3] + caster.outdoorSide[1] * place[7];
        caster.window = (side[0] != 0 || side[1] != 0) && holds(windowWalls, instance);
        caster.door = holds(doorWalls, instance);
        out.push_back(caster);
    });
}

std::array<float, 5> FramePlan::shadowLampBits(const RendererState& s, const Draw& d, const FragmentUniforms& fu, const scene::ObjectLighting* lighting) {
    if (!s.lampsSeen_ || d.instance->neighborHouse || fu.caustics[0] > 0 || fu.unlit > 0 || d.instance->part == scene::Part::Skirt) {
        return {};
    }
    if (fu.lightMap[0] > 0) {
        return {-1, 0, 1, 0, 0};
    }
    if (!lighting || lighting->thumbnailScale > 0) {
        return {};
    }
    const auto instance = static_cast<std::size_t>(d.instance - s.instances_.data());
    const int sim = instance < s.shadowSimKeys_.size() ? s.shadowSims_.placeOf(s.shadowSimKeys_[instance]) : -1;
    const auto& slots = s.lampPicks_.slots();
    constexpr std::size_t kBits = 24;  // whole numbers a float holds
    const bool opening = isOpening(*d.instance);
    std::array<float, 5> bits{0, 0, sim >= 0 ? static_cast<float>(sim + 2) : opening ? 1.25f : 1.0f, 0, 0};
    for (std::size_t i = 0; i < slots.size(); ++i) {
        if (!slots[i].used || !slots[i].ready) {
            continue;
        }
        const auto isLamp = [&](const scene::ObjectLighting::Light& light) {
            const Vec3 apart = sub(light.position, slots[i].lamp.position);
            return light.point && dot(apart, apart) < 1e-4f;
        };
        if (std::any_of(lighting->lights.begin(), lighting->lights.end(), isLamp)) {
            bits[i / kBits] += static_cast<float>(1U << (i % kBits));
        } else if (opening && slots[i].lamp.room != lighting->room) {
            bits[3 + i / kBits] += static_cast<float>(1U << (i % kBits));
        }
    }
    return bits;
}

SunCasterUniforms FramePlan::sunCasterUniforms(const RendererState& s, const ResourceQuery& q, const Draw& d, bool holes) {
    SunCasterUniforms u{};
    const scene::Material* m = d.material;
    u.uvTile[0] = u.uvTile[1] = 1;
    if (!m) {
        return u;
    }
    constexpr float kHairAlpha = 0.5f;
    u.cut[0] = m->alpha == scene::AlphaMode::Mask ? m->alphaReference : m->blendedHair ? kHairAlpha : 0;
    u.cut[1] = m->image >= 0 && q.hasImage(m->image) ? 1.0f : 0.0f;
    u.cut[2] = m->color[3];
    if (holes && m->mask >= 0 && q.hasImage(m->mask)) {
        u.mask[0] = 1;
        u.mask[1] = m->maskMirrored ? 1.0f : 0.0f;
    }
    if (u.cut[0] > 0 || u.mask[0] > 0) {
        const TextureCoordinates shown = showTexture(m, s.lotTime_);
        std::copy(std::begin(shown.tile), std::end(shown.tile), u.uvTile);
        std::copy(std::begin(shown.cross), std::end(shown.cross), u.mask + 2);
    }
    return u;
}

PoolLight poolLight(const std::array<float, 12>& t, const std::array<float, 6>& box, const Vec3& toSun) {
    // The sun in the lot's frame: the lot is only turned and moved into the world.
    const Vec3 sun = normalize({t[0] * toSun[0] + t[4] * toSun[1] + t[8] * toSun[2], t[1] * toSun[0] + t[5] * toSun[1] + t[9] * toSun[2],
                                t[2] * toSun[0] + t[6] * toSun[1] + t[10] * toSun[2]});
    const Vec3 forward = scale(sun, -1);
    Vec3 right = cross(forward, {0, 0, 1});
    right = dot(right, right) > 1e-8f ? normalize(right) : Vec3{1, 0, 0};
    const Vec3 up = cross(right, forward);
    float l = std::numeric_limits<float>::max(), r = std::numeric_limits<float>::lowest();
    float near = l, far = r, top = r;
    for (int c = 0; c < 8; ++c) {
        const Vec3 p{c & 1 ? box[3] + 2 : box[0] - 2, c & 2 ? box[4] + 2 : box[1] - 2, c & 4 ? box[5] + 6 : box[2]};
        l = std::min(l, dot(right, p));
        r = std::max(r, dot(right, p));
        top = std::max(top, dot(up, p));
        near = std::min(near, dot(forward, p));
        far = std::max(far, dot(forward, p));
    }
    const float width = std::max(r - l, 1e-3f), depth = std::max(far - near, 1e-3f);
    const float bottom = top - depth;
    Mat4 lot;
    lot.m = {2 / width * right[0], 2 / width * right[1], 2 / width * right[2], -(r + l) / width,
             2 / depth * up[0],    2 / depth * up[1],    2 / depth * up[2],    -(top + bottom) / depth,
             forward[0] / depth,   forward[1] / depth,   forward[2] / depth,   -near / depth,
             0, 0, 0, 1};
    // World to lot: the transpose of the lot's turn, then back by its place.
    Mat4 toLot;
    toLot.m = {t[0], t[4], t[8], -(t[0] * t[3] + t[4] * t[7] + t[8] * t[11]),
               t[1], t[5], t[9], -(t[1] * t[3] + t[5] * t[7] + t[9] * t[11]),
               t[2], t[6], t[10], -(t[2] * t[3] + t[6] * t[7] + t[10] * t[11]),
               0, 0, 0, 1};
    PoolLight out;
    out.toLot = toLot;
    out.clip = lot * toLot;
    Mat4 toTexture;
    toTexture.m = {0.5f, 0, 0, 0.5f, 0, -0.5f, 0, 0.5f, 0, 0, 1, 0, 0, 0, 0, 1};
    out.texture = toTexture * out.clip;
    return out;
}

CausticsUniforms causticsFrame(float seconds, float brightness) {
    // The game's TiledTextureAnimShaderProgram (8, 4, speed 1): the time's fraction picks the row,
    // the fraction of that the column.
    constexpr float kAcross = 8, kDown = 4;
    const float f = seconds - std::floor(seconds);
    const float row = std::floor(f * kDown);
    const float g = f * kDown - row;
    const float column = std::floor(g * kAcross);
    CausticsUniforms u{};
    u.frame[0] = column / kAcross;
    u.frame[1] = row / kDown;
    u.frame[2] = 1 / kAcross;
    u.frame[3] = 1 / kDown;
    u.color[0] = u.color[1] = u.color[2] = brightness;
    u.color[3] = 1;
    return u;
}

} // namespace ts2::render
