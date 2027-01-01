#include "scene/scene.hpp"

#include "formats/dxt_encode.hpp"
#include "formats/dxt_mips.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <iterator>
#include <new>
#include <system_error>
#include <thread>

namespace ts2::scene {

namespace {

bool dxt(const Image& image) {
    return image.blockFormat == kDxt1 || image.blockFormat == kDxt3 || image.blockFormat == kDxt5;
}

std::size_t fullLevels(std::uint32_t width, std::uint32_t height) {
    std::size_t n = 1;
    while (width > 1 || height > 1) {
        width = std::max(1u, width / 2);
        height = std::max(1u, height / 2);
        ++n;
    }
    return n;
}

} // namespace

bool drawnFromBlocks(const Image& image) {
    return dxt(image) && image.width % 4 == 0 && image.height % 4 == 0 && image.width > 0 && image.height > 0 &&
           image.blockLevels.size() == fullLevels(image.width, image.height);
}

namespace {

bool levelsMissing(const Image& image) {
    return dxt(image) && image.blockLevels.size() == 1 && fullLevels(image.width, image.height) > 1;
}

} // namespace

void makeBlockLevels(Image& image) {
    if (!levelsMissing(image)) {
        return;
    }
    try {
        auto made = dxtmips::smallerLevels(image.blockLevels.front(), image.width, image.height, image.blockFormat);
        std::move(made.begin(), made.end(), std::back_inserter(image.blockLevels));
    } catch (const std::exception&) {
        // Left with its largest level, the image is drawn from its pixels.
    }
}

void makeBlockLevels(Scene& scene) {
    std::vector<Image*> waiting;
    for (auto& image : scene.images) {
        if (levelsMissing(image)) {
            waiting.push_back(&image);
        }
    }
    if (waiting.empty()) {
        return;
    }
    std::atomic<std::size_t> next{0};
    const auto work = [&] {
        for (std::size_t i = next++; i < waiting.size(); i = next++) {
            makeBlockLevels(*waiting[i]);
        }
    };
    const std::size_t threads = std::min<std::size_t>(waiting.size(), std::max(1u, std::thread::hardware_concurrency()));
    std::vector<std::thread> helpers;
    for (std::size_t t = 1; t < threads; ++t) {
        try {
            helpers.emplace_back(work);
        } catch (const std::system_error&) {
            break;
        }
    }
    work();
    for (auto& h : helpers) {
        h.join();
    }
}

int leaveOutLargestLevels(Image& image, int levels) {
    int n = 0;
    while (n < levels && (image.width >> (n + 1)) >= kSmallestKeptSide && (image.height >> (n + 1)) >= kSmallestKeptSide) {
        ++n;
    }
    if (n == 0) {
        return 0;
    }
    const auto count = static_cast<std::size_t>(n);
    const bool blocks = !image.blockLevels.empty();
    if (blocks && !drawnFromBlocks(image)) {
        return 0;
    }
    if (!image.rgba.empty()) {
        // The pixels must already hold the level kept, at its size, or the image keeps every level.
        const std::size_t keptBytes = std::size_t{image.width >> n} * (image.height >> n) * 4;
        if (image.smallerLevels.size() < count || image.smallerLevels[count - 1].size() != keptBytes) {
            return 0;
        }
        image.rgba = std::move(image.smallerLevels[count - 1]);
        image.smallerLevels.erase(image.smallerLevels.begin(), image.smallerLevels.begin() + n);
    } else if (!blocks) {
        return 0;
    }
    if (blocks) {
        image.blockLevels.erase(image.blockLevels.begin(), image.blockLevels.begin() + n);
    }
    image.width >>= n;
    image.height >>= n;
    return n;
}

namespace {

// The next smaller level of 8-bit RGBA pixels, each side halved and rounded down but at least 1.
std::vector<std::uint8_t> halved(const std::vector<std::uint8_t>& rgba, std::uint32_t width, std::uint32_t height) {
    const std::uint32_t w = std::max(1u, width / 2), h = std::max(1u, height / 2);
    std::vector<std::uint8_t> out(std::size_t{w} * h * 4);
    for (std::uint32_t y = 0; y < h; ++y) {
        const std::uint32_t y0 = std::min(2 * y, height - 1), y1 = std::min(2 * y + 1, height - 1);
        for (std::uint32_t x = 0; x < w; ++x) {
            const std::uint32_t x0 = std::min(2 * x, width - 1), x1 = std::min(2 * x + 1, width - 1);
            for (std::size_t c = 0; c < 4; ++c) {
                const auto at = [&](std::uint32_t sx, std::uint32_t sy) { return unsigned{rgba[(std::size_t{sy} * width + sx) * 4 + c]}; };
                out[(std::size_t{y} * w + x) * 4 + c] = static_cast<std::uint8_t>((at(x0, y0) + at(x1, y0) + at(x0, y1) + at(x1, y1) + 2) / 4);
            }
        }
    }
    return out;
}

} // namespace

bool compressWithLevels(Image& image) {
    if (image.width == 0 || image.height == 0 || image.width % 4 != 0 || image.height % 4 != 0 || !image.blockLevels.empty() ||
        image.rgba.size() != std::size_t{image.width} * image.height * 4) {
        return false;
    }
    std::vector<std::vector<std::uint8_t>> levels;
    std::vector<std::uint8_t> pixels = image.rgba;
    std::uint32_t w = image.width, h = image.height;
    while (true) {
        auto blocks = dxt::compressDxt5(pixels, w, h);
        if (blocks.empty()) {
            return false;
        }
        levels.push_back(std::move(blocks));
        if (w == 1 && h == 1) {
            break;
        }
        pixels = halved(pixels, w, h);
        w = std::max(1u, w / 2);
        h = std::max(1u, h / 2);
    }
    image.blockFormat = kDxt5;
    image.blockLevels = std::move(levels);
    return true;
}

bool dropUnusedPoints(Primitive& primitive) {
    Primitive& p = primitive;
    if (!p.joints.empty() || !p.weights.empty() || !p.positionDeltas.empty() || !p.normalDeltas.empty() || !p.morphs.empty() ||
        !p.eyeUvs.empty() || p.positions.size() % 3 != 0) {
        return false;
    }
    const std::size_t points = p.positions.size() / 3;
    const std::array<std::pair<std::vector<float>*, std::size_t>, 7> lists{
        {{&p.positions, 3}, {&p.normals, 3}, {&p.uvs, 2}, {&p.alphas, 1}, {&p.tangents, 3}, {&p.colors, 3}, {&p.lightUvs, 2}}};
    for (const auto& [list, stride] : lists) {
        if (!list->empty() && list->size() != points * stride) {
            return false;
        }
    }
    constexpr std::uint32_t kUnused = 0xFFFFFFFFu;
    std::vector<std::uint32_t> renumbered(points, kUnused);
    std::uint32_t kept = 0;
    for (const std::uint32_t i : p.indices) {
        if (i >= points) {
            return false;
        }
        if (renumbered[i] == kUnused) {
            renumbered[i] = kept++;
        }
    }
    if (kept == points) {
        return false;
    }
    for (const auto& [list, stride] : lists) {
        if (list->empty()) {
            continue;
        }
        std::vector<float> out(std::size_t{kept} * stride);
        for (std::size_t i = 0; i < points; ++i) {
            if (renumbered[i] != kUnused) {
                std::copy_n(list->begin() + static_cast<std::ptrdiff_t>(i * stride), stride, out.begin() + static_cast<std::ptrdiff_t>(renumbered[i] * stride));
            }
        }
        *list = std::move(out);
    }
    for (std::uint32_t& i : p.indices) {
        i = renumbered[i];
    }
    return true;
}

std::vector<bool> imagesUsed(const Scene& scene) {
    std::vector<bool> used(scene.images.size(), false);
    const auto use = [&](int i) {
        if (i >= 0 && static_cast<std::size_t>(i) < used.size()) {
            used[static_cast<std::size_t>(i)] = true;
        }
    };
    for (const auto& instance : scene.instances) {
        use(instance.lightMap);
        use(instance.incidenceMap);
        for (const int mesh : {instance.mesh, instance.detailMesh}) {
            if (mesh < 0 || static_cast<std::size_t>(mesh) >= scene.meshes.size()) {
                continue;
            }
            for (const auto& p : scene.meshes[static_cast<std::size_t>(mesh)].primitives) {
                if (p.material >= 0 && static_cast<std::size_t>(p.material) < scene.materials.size()) {
                    const auto& m = scene.materials[static_cast<std::size_t>(p.material)];
                    m.eachImage(use);
                }
            }
        }
    }
    return used;
}

std::size_t dropPixelsDrawnFromBlocks(Scene& scene, std::size_t first, std::size_t end) {
    std::size_t freed = 0;
    end = std::min(end, scene.images.size());
    for (std::size_t i = first; i < end; ++i) {
        auto& image = scene.images[i];
        if (!drawnFromBlocks(image) || image.rgba.empty()) {
            continue;
        }
        freed += image.rgba.size();
        std::vector<std::uint8_t>{}.swap(image.rgba);
    }
    return freed;
}

Transform Transform::of(const std::array<float, 3>& t, const std::array<float, 4>& q) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    Transform r;
    r.m = {1 - 2 * (y * y + z * z), 2 * (x * y - z * w),     2 * (x * z + y * w),     t[0],
           2 * (x * y + z * w),     1 - 2 * (x * x + z * z), 2 * (y * z - x * w),     t[1],
           2 * (x * z - y * w),     2 * (y * z + x * w),     1 - 2 * (x * x + y * y), t[2]};
    return r;
}

Transform Transform::at(float x, float y, float z, float angle) {
    return of({x, y, z}, {0, 0, std::sin(angle / 2), std::cos(angle / 2)});
}

Transform slotOffset(std::int16_t x, std::int16_t y, std::int16_t height, std::int16_t turn) {
    constexpr float kHundredth = 0.01f, kRadians = 3.14159265f / 180.0f;
    const auto tiles = [](std::int16_t hundredths) { return static_cast<float>(hundredths) * kHundredth; };
    return Transform::at(tiles(x), tiles(y), tiles(height), static_cast<float>(turn) * kRadians);
}

Transform movedOnLot(const Transform& place, std::int16_t x, std::int16_t y, std::int16_t height, std::int16_t turn) {
    const Transform offset = slotOffset(x, y, height, turn);
    Transform moved = place * slotOffset(0, 0, 0, turn);
    for (const std::size_t i : {3, 7, 11}) {
        moved.m[i] = place.m[i] + offset.m[i];
    }
    return moved;
}

std::array<float, 4> Transform::rotation() const {
    // From the largest of the diagonal terms, so the root taken stays well above 0.
    const float trace = m[0] + m[5] + m[10];
    if (trace > 0) {
        const float s = std::sqrt(trace + 1.0f) * 2;
        return {(m[9] - m[6]) / s, (m[2] - m[8]) / s, (m[4] - m[1]) / s, 0.25f * s};
    }
    if (m[0] > m[5] && m[0] > m[10]) {
        const float s = std::sqrt(1.0f + m[0] - m[5] - m[10]) * 2;
        return {0.25f * s, (m[1] + m[4]) / s, (m[2] + m[8]) / s, (m[9] - m[6]) / s};
    }
    if (m[5] > m[10]) {
        const float s = std::sqrt(1.0f + m[5] - m[0] - m[10]) * 2;
        return {(m[1] + m[4]) / s, 0.25f * s, (m[6] + m[9]) / s, (m[2] - m[8]) / s};
    }
    const float s = std::sqrt(1.0f + m[10] - m[0] - m[5]) * 2;
    return {(m[2] + m[8]) / s, (m[6] + m[9]) / s, 0.25f * s, (m[4] - m[1]) / s};
}

Transform Transform::rigidInverse() const {
    Transform r;
    for (int i = 0; i < 3; ++i) {
        for (int k = 0; k < 3; ++k) {
            r.m[i * 4 + k] = m[k * 4 + i];
        }
        r.m[i * 4 + 3] = -(m[3] * m[i] + m[7] * m[4 + i] + m[11] * m[8 + i]);
    }
    return r;
}

Transform Transform::operator*(const Transform& b) const {
    // Sims' skeletons do thousands of these a frame, so this skips the array's bounds checks. Starting from 0 keeps a sum of negative zeros at plain zero.
    Transform r;
    const float* const row = m.data();
    const float* const c = b.m.data();
    float* const out = r.m.data();
    for (int i = 0; i < 12; i += 4) {
        const float x = row[i], y = row[i + 1], z = row[i + 2];
        out[i] = 0.0f + x * c[0] + y * c[4] + z * c[8];
        out[i + 1] = 0.0f + x * c[1] + y * c[5] + z * c[9];
        out[i + 2] = 0.0f + x * c[2] + y * c[6] + z * c[10];
        out[i + 3] = row[i + 3] + x * c[3] + y * c[7] + z * c[11];
    }
    return r;
}

void Transform::apply(float* v, bool point) const {
    const float x = v[0], y = v[1], z = v[2];
    for (int i = 0; i < 3; ++i) {
        v[i] = m[i * 4] * x + m[i * 4 + 1] * y + m[i * 4 + 2] * z + (point ? m[i * 4 + 3] : 0.0f);
    }
}

ObjectLighting withSimLights(const ObjectLighting& lighting) {
    ObjectLighting out = lighting;
    out.lights.insert(out.lights.end(), lighting.simLights.begin(), lighting.simLights.end());
    out.simLights.clear();
    out.pixelDirectionals = ObjectLighting{}.pixelDirectionals;
    auto score = [](const ObjectLighting::Light& l) { return l.color[0] * l.color[0] + l.color[1] * l.color[1] + l.color[2] * l.color[2]; };
    std::stable_sort(out.lights.begin(), out.lights.end(), [&](const auto& a, const auto& b) { return score(a) > score(b); });
    constexpr std::size_t kMaxLights = 8;
    if (out.lights.size() > kMaxLights) {
        out.lights.resize(kMaxLights);
    }
    return out;
}

PixelLights perPixelLights(const ObjectLighting& lighting, std::size_t usable) {
    const std::size_t n = std::min(usable, lighting.lights.size());
    PixelLights out;
    for (std::size_t i = 0; i < n && out.count < std::min<std::size_t>(3, lighting.pixelDirectionals); ++i) {
        if (!lighting.lights[i].point) {
            out.index[out.count++] = i;
        }
    }
    if (out.count < 3) {
        for (const bool spot : {false, true}) {
            const auto& lights = lighting.lights;
            const auto it = std::find_if(lights.begin(), lights.begin() + static_cast<std::ptrdiff_t>(n),
                                         [&](const ObjectLighting::Light& l) { return l.point && l.spot == spot; });
            if (it != lights.begin() + static_cast<std::ptrdiff_t>(n)) {
                out.index[out.count++] = static_cast<std::size_t>(it - lights.begin());
                break;
            }
        }
    }
    return out;
}

} // namespace ts2::scene
