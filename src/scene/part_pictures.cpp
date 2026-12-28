#include "scene/part_pictures.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>

namespace ts2::scene {

namespace {

using Vec3 = std::array<float, 3>;

constexpr unsigned kFiner = 4;
constexpr unsigned kLargestPicture = 512;
constexpr unsigned kTestSize = 64;
// The game's catalog camera, in radians.
constexpr float kTurn = 160 * 3.14159265f / 180, kTilt = 30 * 3.14159265f / 180;
constexpr std::size_t kMostTests = 30000000;  // against broken files
constexpr float kFarthest = 1000;  // metres, a broken mesh's points beyond are left out

float dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

float areaOf(const Vec3& a, const Vec3& b, const Vec3& c) {
    const Vec3 u{b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v{c[0] - a[0], c[1] - a[1], c[2] - a[2]};
    const Vec3 across{u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
    return std::sqrt(dot(across, across)) / 2;
}

// `ahead` points away from the viewer.
struct View {
    Vec3 right, up, ahead;
};

View catalogView(bool behind) {
    const float turn = behind ? kTurn + 3.14159265f : kTurn;
    const float s = std::sin(turn), c = std::cos(turn), ts = std::sin(kTilt), tc = std::cos(kTilt);
    return {{c, -s, 0}, {s * ts, c * ts, tc}, {s * tc, c * tc, -ts}};
}

struct Surface {
    const Primitive* primitive;
    const std::vector<std::uint8_t>* parts;
    std::vector<Vec3> points;
    std::vector<std::array<float, 2>> facing;
};

struct Corner {
    float x, y, depth, light, u, v;
};

float lightOn(const Vec3& normal) {
    constexpr Vec3 kLight{-0.36f, 0.64f, -0.68f};
    return dot(normal, kLight);
}

bool isDrawn(const Primitive& p, const std::vector<std::uint8_t>& parts) {
    const bool hasPart = std::ranges::any_of(parts, [](std::uint8_t part) { return part != kNoPart; });
    return hasPart || (!p.noShadow && p.material != kHiddenMaterial && p.group.find("shadow") == std::string::npos);
}

Surface seenSurface(const Primitive& p, const std::vector<std::uint8_t>& parts, const Transform& place, const View& view) {
    Surface s{&p, &parts, {}, {}};
    const std::size_t count = p.positions.size() / 3;
    const bool hasNormals = p.normals.size() == p.positions.size();
    s.points.resize(count);
    s.facing.resize(hasNormals ? count : 0);
    for (std::size_t i = 0; i < count; ++i) {
        Vec3 at{p.positions[i * 3], p.positions[i * 3 + 1], p.positions[i * 3 + 2]};
        place.apply(at.data(), true);
        s.points[i] = {dot(at, view.right), dot(at, view.up), dot(at, view.ahead)};
        if (hasNormals) {
            Vec3 n{p.normals[i * 3], p.normals[i * 3 + 1], p.normals[i * 3 + 2]};
            place.apply(n.data(), false);
            const Vec3 seen{dot(n, view.right), dot(n, view.up), dot(n, view.ahead)};
            const float length = std::sqrt(dot(seen, seen));
            if (length > 1e-6f && std::isfinite(length)) {
                s.facing[i] = {lightOn(seen) / length, seen[2] / length};
            }
        }
    }
    return s;
}

bool isNear(const Vec3& p) {
    return std::ranges::all_of(p, [](float v) { return std::fabs(v) <= kFarthest; });
}

std::optional<std::array<std::uint32_t, 3>> triangleOf(const Surface& s, std::size_t triangle) {
    std::array<std::uint32_t, 3> at{};
    for (std::size_t k = 0; k < 3; ++k) {
        at[k] = s.primitive->indices[triangle * 3 + k];
        if (at[k] >= s.points.size() || !isNear(s.points[at[k]])) {
            return std::nullopt;
        }
    }
    return at;
}

std::size_t triangleCount(const Surface& s) { return std::min(s.primitive->indices.size() / 3, s.parts->size()); }

struct Frame {
    float x = 0, y = 0, side = 1;
};

Frame frameOf(const std::vector<Surface>& surfaces) {
    constexpr float kLargest = std::numeric_limits<float>::max();
    std::array<float, 2> low{kLargest, kLargest}, high{-kLargest, -kLargest};
    for (const Surface& s : surfaces) {
        for (std::size_t t = 0; t < triangleCount(s); ++t) {
            const auto corners = triangleOf(s, t);
            for (std::size_t k = 0; corners && k < 3; ++k) {
                for (std::size_t axis = 0; axis < 2; ++axis) {
                    low[axis] = std::min(low[axis], s.points[(*corners)[k]][axis]);
                    high[axis] = std::max(high[axis], s.points[(*corners)[k]][axis]);
                }
            }
        }
    }
    if (low[0] > high[0]) {
        return {};
    }
    return {(low[0] + high[0]) / 2, (low[1] + high[1]) / 2, std::max({high[0] - low[0], high[1] - low[1], 1e-3f})};
}

struct Drawing {
    explicit Drawing(unsigned samples)
        : side(samples), depth(std::size_t{samples} * samples, std::numeric_limits<float>::max()), part(depth.size(), kNoPart), shade(depth.size(), 0) {}

    unsigned side;
    std::vector<float> depth;
    std::vector<std::uint8_t> part;
    std::vector<float> shade;
    std::size_t tests = 0;
    float area = 0;  // square metres
    Frame frame{};

    bool empty(std::size_t at) const { return depth[at] == std::numeric_limits<float>::max(); }

    std::size_t sample(std::size_t pixelX, std::size_t pixelY, unsigned i) const { return (pixelY * kFiner + i / kFiner) * side + pixelX * kFiner + i % kFiner; }

    void triangle(const std::array<Corner, 3>& c, std::uint8_t number, const PartMap* holes);
    Frame drawnFrame() const;
    std::optional<Frame> closeUp(std::uint8_t number) const;
};

bool isHole(const PartMap& map, float u, float v) {
    if (!std::isfinite(u) || !std::isfinite(v)) {
        return false;
    }
    const auto texel = [](float at, std::uint32_t size) {
        return std::min(static_cast<std::uint32_t>((at - std::floor(at)) * static_cast<float>(size)), size - 1);
    };
    return map.hole[std::size_t{texel(v, map.height)} * map.width + texel(u, map.width)];
}

void Drawing::triangle(const std::array<Corner, 3>& c, std::uint8_t number, const PartMap* holes) {
    const float twice = (c[1].x - c[0].x) * (c[2].y - c[0].y) - (c[2].x - c[0].x) * (c[1].y - c[0].y);
    if (std::fabs(twice) < 1e-6f) {
        return;
    }
    const float most = static_cast<float>(side);
    const auto range = [&](float a, float b, float d) {
        const float low = std::clamp(std::min({a, b, d}) - 0.5f, 0.0f, most), high = std::clamp(std::max({a, b, d}) + 0.5f, 0.0f, most);
        return std::array{static_cast<unsigned>(low), static_cast<unsigned>(high)};
    };
    const auto [left, right] = range(c[0].x, c[1].x, c[2].x);
    const auto [top, bottom] = range(c[0].y, c[1].y, c[2].y);
    tests += (right - left + std::size_t{1}) * (bottom - top + std::size_t{1});
    for (unsigned y = top; y < bottom && tests <= kMostTests; ++y) {
        const float py = static_cast<float>(y) + 0.5f;
        for (unsigned x = left; x < right; ++x) {
            const float px = static_cast<float>(x) + 0.5f;
            const float w1 = ((px - c[0].x) * (c[2].y - c[0].y) - (c[2].x - c[0].x) * (py - c[0].y)) / twice;
            const float w2 = ((c[1].x - c[0].x) * (py - c[0].y) - (px - c[0].x) * (c[1].y - c[0].y)) / twice;
            const float w0 = 1 - w1 - w2;
            if (w0 < 0 || w1 < 0 || w2 < 0) {
                continue;
            }
            const auto mix = [&](float Corner::*of) { return w0 * c[0].*of + w1 * c[1].*of + w2 * c[2].*of; };
            const std::size_t at = std::size_t{y} * side + x;
            const float z = mix(&Corner::depth);
            if (z < depth[at] && (holes == nullptr || !isHole(*holes, mix(&Corner::u), mix(&Corner::v)))) {
                depth[at] = z;
                part[at] = number;
                shade[at] = 0.72f + 0.28f * std::clamp(mix(&Corner::light), -1.0f, 1.0f);
            }
        }
    }
}

Frame Drawing::drawnFrame() const {
    unsigned left = side, right = 0, top = side, bottom = 0;
    for (std::size_t at = 0; at < depth.size(); ++at) {
        if (!empty(at)) {
            const unsigned x = static_cast<unsigned>(at % side), y = static_cast<unsigned>(at / side);
            left = std::min(left, x);
            right = std::max(right, x + 1);
            top = std::min(top, y);
            bottom = std::max(bottom, y + 1);
        }
    }
    if (left >= right) {
        return frame;
    }
    const float scale = frame.side / static_cast<float>(side), half = static_cast<float>(side) / 2;
    return {frame.x + (static_cast<float>(left + right) / 2 - half) * scale, frame.y - (static_cast<float>(top + bottom) / 2 - half) * scale,
            static_cast<float>(std::max(right - left, bottom - top)) * scale};
}

std::optional<Frame> Drawing::closeUp(std::uint8_t number) const {
    constexpr float kSmall = 0.02f;
    constexpr float kNearest = 0.08f, kFurthest = 0.34f, kAround = 5;
    constexpr unsigned kCells = 12;
    struct Cell {
        unsigned samples = 0;
        float x = 0, y = 0;
    };
    std::array<Cell, std::size_t{kCells} * kCells> cells{};
    std::size_t all = 0;
    for (std::size_t at = 0; at < part.size(); ++at) {
        if (part[at] == number) {
            const auto x = static_cast<unsigned>(at % side), y = static_cast<unsigned>(at / side);
            Cell& cell = cells[std::size_t{y * kCells / side} * kCells + x * kCells / side];
            ++cell.samples;
            cell.x += static_cast<float>(x);
            cell.y += static_cast<float>(y);
            ++all;
        }
    }
    if (all == 0 || static_cast<float>(all) > kSmall * static_cast<float>(part.size())) {
        return std::nullopt;
    }
    const Cell& most = *std::ranges::max_element(cells, {}, &Cell::samples);
    const float closer = std::clamp(kAround * std::sqrt(static_cast<float>(most.samples) / static_cast<float>(part.size())), kNearest, kFurthest);
    const float scale = frame.side / static_cast<float>(side), half = static_cast<float>(side) / 2, count = static_cast<float>(most.samples);
    return Frame{frame.x + (most.x / count - half) * scale, frame.y - (most.y / count - half) * scale, frame.side * closer};
}

void drawSurface(Drawing& drawing, const Surface& s, const MeshParts& parts) {
    const Frame& frame = drawing.frame;
    const Primitive& p = *s.primitive;
    const bool hasUvs = p.uvs.size() / 2 >= s.points.size();
    const float scale = static_cast<float>(drawing.side) / frame.side, half = static_cast<float>(drawing.side) / 2;
    for (std::size_t t = 0; t < triangleCount(s); ++t) {
        const auto corners = triangleOf(s, t);
        if (!corners) {
            continue;
        }
        std::array<Corner, 3> c{};
        float away = 0;
        drawing.area += areaOf(s.points[(*corners)[0]], s.points[(*corners)[1]], s.points[(*corners)[2]]);
        for (std::size_t k = 0; k < 3; ++k) {
            const std::size_t i = (*corners)[k];
            c[k] = {half + (s.points[i][0] - frame.x) * scale, half - (s.points[i][1] - frame.y) * scale, s.points[i][2], 0, 0, 0};
            if (!s.facing.empty()) {
                c[k].light = s.facing[i][0];
                away += s.facing[i][1];
            }
            if (hasUvs) {
                c[k].u = p.uvs[i * 2];
                c[k].v = p.uvs[i * 2 + 1];
            }
        }
        for (Corner& corner : c) {
            corner.light = away > 0 ? -corner.light : corner.light;
        }
        const std::uint8_t number = (*s.parts)[t];
        const PartMap* map = number < parts.parts.size() && parts.parts[number].texture < parts.maps.size() ? &parts.maps[parts.parts[number].texture] : nullptr;
        const bool cut = map != nullptr && hasUvs && !map->hole.empty() && map->hole.size() == std::size_t{map->width} * map->height;
        drawing.triangle(c, number, cut ? map : nullptr);
    }
}

bool seeThrough(const PlacedMesh& placed, std::size_t primitive) { return primitive < placed.seeThrough.size() && placed.seeThrough[primitive]; }

Drawing drawObject(std::span<const PlacedMesh> meshes, const MeshParts& parts, unsigned samples, bool behind, bool withGlass,
                   const std::optional<Frame>& near = std::nullopt) {
    const View view = catalogView(behind);
    std::vector<Surface> surfaces;
    for (std::size_t m = 0; m < std::min(meshes.size(), parts.ofTriangle.size()); ++m) {
        const std::size_t count = meshes[m].mesh != nullptr ? std::min(meshes[m].mesh->primitives.size(), parts.ofTriangle[m].size()) : 0;
        for (std::size_t i = 0; i < count; ++i) {
            if (const Primitive& p = meshes[m].mesh->primitives[i]; (withGlass || !seeThrough(meshes[m], i)) && isDrawn(p, parts.ofTriangle[m][i])) {
                surfaces.push_back(seenSurface(p, parts.ofTriangle[m][i], meshes[m].place, view));
            }
        }
    }
    const auto drawIn = [&](const Frame& frame) {
        Drawing drawing(samples);
        drawing.frame = frame;
        for (const Surface& s : surfaces) {
            drawSurface(drawing, s, parts);
        }
        return drawing;
    };
    if (near) {
        return drawIn(*near);
    }
    const Frame frame = frameOf(surfaces);
    Drawing drawing = drawIn(frame);
    const Frame drawn = drawing.drawnFrame();
    return drawn.side < frame.side * 0.95f ? drawIn(drawn) : drawing;
}

struct Shown {
    std::vector<float> share;
    std::vector<bool> enough;
};

Shown shownParts(const Drawing& drawing, const std::vector<MeshPart>& parts) {
    constexpr float kLeastShare = 3.0f / (kTestSize * kTestSize);
    constexpr float kLeastOfArea = 0.08f;
    constexpr unsigned kLeastSamples = kFiner * kFiner / 2;
    const unsigned size = drawing.side / kFiner;
    Shown out{std::vector<float>(parts.size(), 0.0f), std::vector<bool>(parts.size(), false)};
    float filled = 0;
    std::array<unsigned, 256> samples{};
    for (std::size_t pixel = 0; pixel < std::size_t{size} * size; ++pixel) {
        samples.fill(0);
        for (unsigned i = 0; i < kFiner * kFiner; ++i) {
            const std::size_t at = drawing.sample(pixel % size, pixel / size, i);
            filled += drawing.empty(at) ? 0.0f : 1.0f / (kFiner * kFiner);
            ++samples[drawing.part[at]];
        }
        for (std::size_t i = 0; i < std::min(parts.size(), std::size_t{kNoPart}); ++i) {
            out.share[i] += samples[i] >= kLeastSamples ? 1.0f : 0.0f;
        }
    }
    const float pixels = static_cast<float>(size) * static_cast<float>(size);
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const float usual = filled * parts[i].area / std::max(drawing.area, 1e-9f);
        out.enough[i] = out.share[i] >= std::max(kLeastShare * pixels, kLeastOfArea * usual);
        out.share[i] /= pixels;
    }
    return out;
}

Image coloured(const Drawing& drawing, unsigned size, std::uint8_t part, const std::array<std::uint8_t, 3>& highlight, const std::array<std::uint8_t, 3>& plain) {
    Image image;
    image.width = image.height = size;
    image.rgba.assign(std::size_t{size} * size * 4, 0);
    for (unsigned y = 0; y < size; ++y) {
        for (unsigned x = 0; x < size; ++x) {
            std::array<float, 3> sum{};
            unsigned filled = 0;
            for (unsigned i = 0; i < kFiner * kFiner; ++i) {
                const std::size_t at = drawing.sample(x, y, i);
                if (drawing.empty(at)) {
                    continue;
                }
                ++filled;
                const auto& colour = drawing.part[at] == part ? highlight : plain;
                for (std::size_t k = 0; k < 3; ++k) {
                    sum[k] += static_cast<float>(colour[k]) * drawing.shade[at];
                }
            }
            if (filled > 0) {
                std::uint8_t* pixel = &image.rgba[(std::size_t{y} * size + x) * 4];
                for (std::size_t k = 0; k < 3; ++k) {
                    pixel[k] = static_cast<std::uint8_t>(std::min(sum[k] / static_cast<float>(filled) + 0.5f, 255.0f));
                }
                pixel[3] = static_cast<std::uint8_t>(filled * 255 / (kFiner * kFiner));
            }
        }
    }
    return image;
}

class Views {
public:
    struct Seen {
        Drawing drawing;
        Shown shown;
    };

    Views(std::span<const PlacedMesh> meshes, const MeshParts& parts, unsigned size)
        : meshes_(meshes), parts_(parts), size_(size), glass_(parts.parts.size(), true) {
        for (std::size_t m = 0; m < std::min(meshes.size(), parts.ofTriangle.size()); ++m) {
            for (std::size_t i = 0; i < parts.ofTriangle[m].size(); ++i) {
                for (const std::uint8_t part : parts.ofTriangle[m][i]) {
                    if (part < glass_.size() && !seeThrough(meshes[m], i)) {
                        glass_[part] = false;
                    }
                }
            }
        }
    }

    const Seen& of(std::size_t part, bool behind) {
        auto& seen = seen_[behind ? 1 : 0][glass_[part] ? 1 : 0];
        if (!seen) {
            Drawing drawing = drawObject(meshes_, parts_, size_ * kFiner, behind, glass_[part]);
            Shown shown = shownParts(drawing, parts_.parts);
            seen = Seen{std::move(drawing), std::move(shown)};
        }
        return *seen;
    }

    Image picture(std::uint8_t part, bool behind, const std::array<std::uint8_t, 3>& highlight, const std::array<std::uint8_t, 3>& plain) {
        const Drawing& whole = of(part, behind).drawing;
        const auto near = whole.closeUp(part);
        return coloured(near ? drawObject(meshes_, parts_, size_ * kFiner, behind, glass_[part], near) : whole, size_, part, highlight, plain);
    }

private:
    std::span<const PlacedMesh> meshes_;
    const MeshParts& parts_;
    unsigned size_;
    std::vector<bool> glass_;
    std::array<std::array<std::optional<Seen>, 2>, 2> seen_;
};

} // namespace

std::vector<bool> partsShown(std::span<const PlacedMesh> meshes, const MeshParts& parts) {
    Views views(meshes, parts, kTestSize);
    std::vector<bool> shown(parts.parts.size(), false);
    for (std::size_t i = 0; i < shown.size(); ++i) {
        shown[i] = views.of(i, false).shown.enough[i] || views.of(i, true).shown.enough[i];
    }
    return shown;
}

std::vector<Image> partPictures(std::span<const PlacedMesh> meshes, const MeshParts& parts, unsigned size,
                                std::array<std::uint8_t, 3> highlight, std::array<std::uint8_t, 3> plain) {
    size = std::clamp(size, 1u, kLargestPicture);
    Views views(meshes, parts, size);
    std::vector<Image> pictures;
    for (std::size_t i = 0; i < std::min(parts.parts.size(), std::size_t{kNoPart}); ++i) {
        constexpr float kMuchBetter = 1.5f;
        const Shown& front = views.of(i, false).shown;
        const bool turned = !front.enough[i] && views.of(i, true).shown.share[i] > kMuchBetter * front.share[i];
        pictures.push_back(views.picture(static_cast<std::uint8_t>(i), turned, highlight, plain));
    }
    return pictures;
}

} // namespace ts2::scene
