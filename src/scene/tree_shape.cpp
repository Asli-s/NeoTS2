#include "scene/tree_shape.hpp"

#include "formats/scenegraph.hpp"
#include "scene/object_shadow.hpp"
#include "scene/season_look.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <numeric>
#include <utility>
#include <vector>

namespace ts2::scene {

namespace {

constexpr std::size_t kRows = 24;

// A tree's leaves as seen from the side: how far they reach from the trunk at each height, where they
// begin and end, and their average colour.
struct Crown {
    std::array<float, kRows> reach{};  // by height, from the ground to `top`
    float bottom = 0, top = 0;
    std::array<double, 3> color{};
};

std::vector<std::uint8_t> pixelsOf(const Image& image) {
    if (!image.rgba.empty() || image.blockLevels.empty()) {
        return image.rgba;
    }
    return scenegraph::decodeRgba(image.blockLevels.front(), image.width, image.height, image.blockFormat);
}

// Calls `visit` for points spread over the mesh where its pictures aren't cut out, with the primitive, its
// triangle's first index, the point's place and its pixel.
template <typename Visit>
void eachPixel(const Scene& scene, const Mesh& mesh, Visit visit) {
    std::map<int, std::vector<std::uint8_t>> decoded;
    for (const auto& p : mesh.primitives) {
        if (p.material < 0 || static_cast<std::size_t>(p.material) >= scene.materials.size()) {
            continue;
        }
        const Material& material = scene.materials[static_cast<std::size_t>(p.material)];
        const int index = material.image;
        if (index < 0 || static_cast<std::size_t>(index) >= scene.images.size()) {
            continue;
        }
        const Image& image = scene.images[static_cast<std::size_t>(index)];
        auto [pixels, added] = decoded.try_emplace(index);
        if (added) {
            pixels->second = pixelsOf(image);
        }
        const std::size_t points = std::min(p.positions.size() / 3, p.uvs.size() / 2);
        if (image.width == 0 || image.height == 0 || pixels->second.size() < std::size_t{image.width} * image.height * 4) {
            continue;
        }
        // Points along each side of a triangle: many on the few large ones of a picture.
        const int steps = p.indices.size() > 300 ? 6 : 24;
        for (std::size_t t = 0; t + 2 < p.indices.size(); t += 3) {
            const std::array<std::size_t, 3> corner{p.indices[t], p.indices[t + 1], p.indices[t + 2]};
            if (std::ranges::any_of(corner, [&](std::size_t c) { return c >= points; })) {
                continue;
            }
            for (int i = 0; i <= steps; ++i) {
                for (int j = 0; i + j <= steps; ++j) {
                    const float part = 1.0f / static_cast<float>(steps);
                    const std::array<float, 3> share{static_cast<float>(i) * part, static_cast<float>(j) * part, static_cast<float>(steps - i - j) * part};
                    std::array<float, 3> at{};
                    std::array<float, 2> uv{};
                    for (std::size_t c = 0; c < 3; ++c) {
                        for (std::size_t k = 0; k < 3; ++k) {
                            at[k] += share[c] * p.positions[corner[c] * 3 + k];
                        }
                        for (std::size_t k = 0; k < 2; ++k) {
                            uv[k] += share[c] * p.uvs[corner[c] * 2 + k];
                        }
                    }
                    if (!std::isfinite(uv[0]) || !std::isfinite(uv[1])) {
                        continue;
                    }
                    const auto texel = [](float v, std::uint32_t size) {
                        return std::min(static_cast<std::size_t>((v - std::floor(v)) * static_cast<float>(size)), std::size_t{size} - 1);
                    };
                    const std::uint8_t* pixel = &pixels->second[(texel(uv[1], image.height) * image.width + texel(uv[0], image.width)) * 4];
                    if (pixel[3] >= 128) {
                        visit(p, t, at, pixel);
                    }
                }
            }
        }
    }
}

// Whether a pixel shows a leaf: it is clearly more green than red or blue, as bark is not.
bool isLeaf(const std::uint8_t* pixel) {
    constexpr int kGreener = 115;  // percent
    return pixel[1] * 100 > std::max(pixel[0], pixel[2]) * kGreener;
}

// Calls `leaf` with the place and colour of points spread over the mesh where its pictures show leaves.
template <typename Leaf>
void eachLeaf(const Scene& scene, const Mesh& mesh, Leaf leaf) {
    eachPixel(scene, mesh, [&](const Primitive& p, std::size_t, const std::array<float, 3>& at, const std::uint8_t* pixel) {
        if (isLeaf(pixel)) {
            const auto& color = scene.materials[static_cast<std::size_t>(p.material)].color;
            leaf(at, {pixel[0] * color[0], pixel[1] * color[1], pixel[2] * color[2]});
        }
    });
}

Crown crownOf(const Scene& scene, const Mesh& mesh) {
    constexpr float kGrass = 0.1f;  // leaves below this share of the height are grass at the trunk's foot
    Crown crown;
    eachLeaf(scene, mesh, [&](const std::array<float, 3>& at, const std::array<float, 3>&) { crown.top = std::max(crown.top, at[2]); });
    if (!(crown.top > 0) || !std::isfinite(crown.top)) {
        return {};
    }
    double count = 0;
    eachLeaf(scene, mesh, [&](const std::array<float, 3>& at, const std::array<float, 3>& color) {
        if (!(at[2] > kGrass * crown.top)) {
            return;
        }
        const auto row = std::min(static_cast<std::size_t>(at[2] / crown.top * kRows), kRows - 1);
        crown.reach[row] = std::max(crown.reach[row], std::sqrt(at[0] * at[0] + at[1] * at[1]));
        for (std::size_t k = 0; k < 3; ++k) {
            crown.color[k] += color[k];
        }
        ++count;
    });
    for (double& c : crown.color) {
        c /= std::max(count, 1.0);
    }
    // The crown begins where the leaves first reach out clearly. A few hang lower, by the trunk.
    const float clear = *std::ranges::max_element(crown.reach) * 0.4f;
    const auto first = std::ranges::find_if(crown.reach, [&](float reach) { return reach >= clear; });
    crown.bottom = static_cast<float>(first - crown.reach.begin()) * crown.top / kRows;
    return crown;
}

// How far the leaves reach at a height, between the rows around it. 0 where there are none.
float reachAt(const Crown& crown, float height) {
    const float row = std::clamp(height / crown.top * kRows - 0.5f, 0.0f, static_cast<float>(kRows - 1));
    const auto low = static_cast<std::size_t>(row);
    const std::size_t high = std::min(low + 1, kRows - 1);
    const float share = row - static_cast<float>(low);
    return crown.reach[low] * (1 - share) + crown.reach[high] * share;
}

// How each height of the full tree maps to the shaped one: its new height and how much wider it gets.
struct Fit {
    float height = 0, width = 1;
};

Fit fitAt(const Crown& from, const Crown& to, float z) {
    const bool crown = z > from.bottom;
    const float height = crown ? to.bottom + (z - from.bottom) / (from.top - from.bottom) * (to.top - to.bottom) : z / from.bottom * to.bottom;
    const auto width = [&](float own, float other) {
        const float a = reachAt(from, own), b = reachAt(to, other);
        return a > 0 && b > 0 ? std::clamp(b / a, 0.5f, 1.8f) : 1.0f;
    };
    // Averaged over a few heights, so that branches bend instead of breaking.
    const float step = (from.top - from.bottom) / 12, otherStep = (to.top - to.bottom) / 12;
    const float own = std::max(z, from.bottom), other = std::max(height, to.bottom);
    float sum = 0;
    for (int k = -2; k <= 2; ++k) {
        sum += width(std::clamp(own + static_cast<float>(k) * step, from.bottom, from.top), std::clamp(other + static_cast<float>(k) * otherStep, to.bottom, to.top));
    }
    // The trunk below the crown goes back to the tree's overall size at the ground.
    const float overall = to.top / from.top;
    const float share = crown ? 1.0f : z > 0 ? z / from.bottom : 0.0f;
    return {height, overall + (sum / 5 - overall) * share};
}

// A leaf's green made softer where it is purer than leaves are. The neighborhood's tree pictures have next
// to no blue, so many of their greens look neon beside the lots' trees.
std::array<double, 3> softGreen(const std::array<double, 3>& color) {
    constexpr double kPurest = 0.74;    // how far the least of the three may lie below the most, of the most
    constexpr double kLeastRed = 0.62;  // of its green
    const auto [least, most] = std::ranges::minmax(color);
    if (most - least <= kPurest * most) {
        return color;
    }
    const double grey = 0.3 * color[0] + 0.59 * color[1] + 0.11 * color[2];
    const double kept = kPurest * grey / (most - least - kPurest * (most - grey));
    std::array<double, 3> soft{};
    for (std::size_t k = 0; k < 3; ++k) {
        soft[k] = grey + (color[k] - grey) * kept;
    }
    soft[0] = std::max(soft[0], soft[1] * kLeastRed);
    return soft;
}

// The colour that turns leaves of the colour `from` into `to`, softened. Flat pictures catch more light than leaves
// that face every way, which `brighter` makes up for.
std::array<float, 3> leafTint(const std::array<double, 3>& from, const std::array<double, 3>& to, double brighter) {
    constexpr double kBrightest = 104;  // the most green it may reach
    const std::array<double, 3> soft = softGreen(to);
    brighter = std::min(brighter, kBrightest / std::max(soft[1], 1.0));
    std::array<float, 3> tint{};
    for (std::size_t k = 0; k < 3; ++k) {
        tint[k] = static_cast<float>(std::clamp(soft[k] * brighter / std::max(from[k], 1.0), 0.4, 2.5));
    }
    return tint;
}

// The average colour of a mesh's leaves, black without any.
std::array<double, 3> leafColor(const Scene& scene, const Mesh& mesh) {
    std::array<double, 3> color{};
    double count = 0;
    eachLeaf(scene, mesh, [&](const std::array<float, 3>&, const std::array<float, 3>& c) {
        for (std::size_t k = 0; k < 3; ++k) {
            color[k] += c[k];
        }
        ++count;
    });
    for (double& c : color) {
        c /= std::max(count, 1.0);
    }
    return color;
}

struct Box {
    std::array<float, 3> low{1e9f, 1e9f, 1e9f}, high{-1e9f, -1e9f, -1e9f};

    void add(const float* at) {
        for (std::size_t k = 0; k < 3; ++k) {
            low[k] = std::min(low[k], at[k]);
            high[k] = std::max(high[k], at[k]);
        }
    }
    float middle(std::size_t k) const { return (low[k] + high[k]) / 2; }
    float half(std::size_t k) const { return (high[k] - low[k]) / 2; }
};

bool isShadow(const Primitive& p) {
    return objectshadow::isShadowGroup(p.group) || p.group.ends_with("shadow") || p.group.ends_with("shadows");
}

struct Bush {
    Box box;
    Mesh pictures;
};

bool sound(const Primitive& p) {
    const std::size_t points = std::min(p.positions.size() / 3, p.uvs.size() / 2);
    return std::ranges::all_of(p.indices, [&](std::uint32_t i) { return i < points; }) &&
           std::ranges::all_of(p.positions, [](float v) { return std::isfinite(v) && std::abs(v) < 1e6f; });
}

// The bushes of a simple hedge. Its triangles join into pictures where they share corners, and pictures
// around the same middle are one bush. None for a mesh too detailed to be such a hedge, such as a custom one.
std::vector<Bush> bushesOf(const Mesh& simple) {
    constexpr std::size_t kMostTriangles = 1000;
    constexpr float kSameMiddle = 0.6f;
    std::vector<Bush> bushes;
    for (const auto& p : simple.primitives) {
        if (isShadow(p)) {
            continue;
        }
        if (p.indices.size() / 3 > kMostTriangles || !sound(p)) {
            return {};
        }
        // Every corner leads to another of its picture, and the last one to itself.
        std::vector<std::size_t> joined(p.positions.size() / 3);
        std::iota(joined.begin(), joined.end(), std::size_t{0});
        const auto last = [&](std::size_t i) {
            while (joined[i] != i) {
                i = joined[i] = joined[joined[i]];
            }
            return i;
        };
        std::map<std::array<long, 3>, std::size_t> places;
        for (std::size_t i = 0; i < joined.size(); ++i) {
            const float* at = &p.positions[i * 3];
            const auto [same, added] = places.try_emplace({std::lround(at[0] * 100), std::lround(at[1] * 100), std::lround(at[2] * 100)}, i);
            joined[last(i)] = last(same->second);
        }
        for (std::size_t t = 0; t + 2 < p.indices.size(); t += 3) {
            joined[last(p.indices[t + 1])] = last(p.indices[t]);
            joined[last(p.indices[t + 2])] = last(p.indices[t]);
        }
        struct Picture {
            Box box;
            std::vector<std::uint32_t> indices;
        };
        std::map<std::size_t, Picture> pictures;
        for (std::size_t t = 0; t + 2 < p.indices.size(); t += 3) {
            Picture& picture = pictures[last(p.indices[t])];
            for (std::size_t k = t; k < t + 3; ++k) {
                picture.box.add(&p.positions[std::size_t{p.indices[k]} * 3]);
                picture.indices.push_back(p.indices[k]);
            }
        }
        for (auto& [first, picture] : pictures) {
            const Box& box = picture.box;
            auto bush = std::ranges::find_if(bushes, [&](const Bush& b) {
                return std::hypot(b.box.middle(0) - box.middle(0), b.box.middle(1) - box.middle(1)) < kSameMiddle;
            });
            if (bush == bushes.end()) {
                bush = bushes.insert(bushes.end(), Bush{});
            }
            bush->box.add(box.low.data());
            bush->box.add(box.high.data());
            Primitive part = p;
            part.indices = std::move(picture.indices);
            bush->pictures.primitives.push_back(std::move(part));
        }
    }
    return bushes;
}

// A tree's crown alone: its triangles whose pictures show more green than red, above the trunk. A `bare`
// tree is kept whole.
Mesh crownLeaves(const Scene& scene, const Mesh& full, bool bare = false) {
    constexpr float kTrunk = 0.32f;  // of the tree's height
    float top = 0;
    for (const auto& p : full.primitives) {
        if (!sound(p)) {
            return {};
        }
        for (std::size_t i = 2; i < p.positions.size(); i += 3) {
            top = std::max(top, p.positions[i]);
        }
    }
    std::map<const Primitive*, std::vector<int>> green;  // by triangle: its green points less its red ones
    eachPixel(scene, full, [&](const Primitive& p, std::size_t t, const std::array<float, 3>& at, const std::uint8_t* pixel) {
        auto& own = green[&p];
        own.resize(p.indices.size() / 3);
        own[t / 3] += bare || (at[2] > kTrunk * top && pixel[1] > pixel[0]) ? 1 : -1;
    });
    Mesh crown;
    for (const auto& p : full.primitives) {
        const auto known = green.find(&p);
        if (known == green.end() || objectshadow::isShadowGroup(p.group)) {
            continue;
        }
        Primitive leaves = p;
        leaves.indices.clear();
        leaves.lighter.clear();
        for (std::size_t t = 0; t < known->second.size(); ++t) {
            if (known->second[t] > 0) {
                leaves.indices.insert(leaves.indices.end(), p.indices.begin() + static_cast<std::ptrdiff_t>(t * 3),
                                      p.indices.begin() + static_cast<std::ptrdiff_t>(t * 3 + 3));
            }
        }
        if (!leaves.indices.empty()) {
            crown.primitives.push_back(std::move(leaves));
        }
    }
    return crown;
}

// A pine's needles or an autumn bush's leaves: how high and how far from the trunk they reach, and their
// average colour.
struct Needles {
    float top = 0, reach = 0;
    std::array<double, 3> color{};
};

Needles needlesOf(const Scene& scene, const Mesh& mesh) {
    Needles needles;
    double count = 0;
    eachPixel(scene, mesh, [&](const Primitive& p, std::size_t, const std::array<float, 3>& at, const std::uint8_t* pixel) {
        const Material& material = scene.materials[static_cast<std::size_t>(p.material)];
        if (material.alpha == AlphaMode::Blend) {
            return;
        }
        needles.top = std::max(needles.top, at[2]);
        needles.reach = std::max(needles.reach, std::hypot(at[0], at[1]));
        for (std::size_t k = 0; k < 3; ++k) {
            needles.color[k] += pixel[k] * material.color[k];
        }
        ++count;
    });
    for (double& c : needles.color) {
        c /= std::max(count, 1.0);
    }
    return needles;
}

// A fir taken apart: its boughs, whose pictures are mostly green, and the rest. Bark has some green too.
struct FirParts {
    Mesh boughs, rest;
};

// The fir in another season, taken apart like `parts`, which are its summer ones.
FirParts partsLike(const FirParts& parts, const Mesh& fir) {
    FirParts out;
    for (const auto& p : fir.primitives) {
        const bool rest = std::ranges::any_of(parts.rest.primitives, [&](const Primitive& r) { return withoutSeason(r.group) == withoutSeason(p.group); });
        (rest ? out.rest : out.boughs).primitives.push_back(p);
    }
    return out;
}

FirParts partsOf(const Scene& scene, const Mesh& fir) {
    std::map<const Primitive*, int> green;  // the green points less the others
    eachPixel(scene, fir, [&](const Primitive& p, std::size_t, const std::array<float, 3>&, const std::uint8_t* pixel) { green[&p] += isLeaf(pixel) ? 1 : -1; });
    FirParts parts;
    for (const auto& p : fir.primitives) {
        const auto known = green.find(&p);
        (known != green.end() && known->second > 0 ? parts.boughs : parts.rest).primitives.push_back(p);
    }
    return parts;
}

// How a fir's boughs become a pine's.
struct Hang {
    float high = 1, wide = 1;  // how much higher and wider they get
    float turn = 0;            // about the trunk, in radians
    float drop = 0;            // how far they hang down for each step away from the trunk
};

void hangBoughs(Primitive& p, const Hang& hang) {
    constexpr float kMostDrop = 0.85f;  // of a bough's height, so that the lowest stay off the ground
    const float c = std::cos(hang.turn), s = std::sin(hang.turn);
    const auto turned = [&](float* v) {
        const float x = v[0], y = v[1];
        v[0] = x * c - y * s;
        v[1] = x * s + y * c;
    };
    const auto scaledToOne = [](float* v) {
        const float length = std::hypot(v[0], v[1], v[2]);
        for (std::size_t k = 0; k < 3 && length > 0; ++k) {
            v[k] /= length;
        }
    };
    for (std::size_t i = 0; i + 2 < p.positions.size(); i += 3) {
        float* at = &p.positions[i];
        turned(at);
        at[0] *= hang.wide;
        at[1] *= hang.wide;
        at[2] *= hang.high;
        const float away = std::hypot(at[0], at[1]);
        const float outX = away > 0 ? at[0] / away : 0, outY = away > 0 ? at[1] / away : 0;
        at[2] -= std::min(hang.drop * away, kMostDrop * std::max(at[2], 0.0f));
        // The light falls on the hanging bough, not on the level one.
        if (i + 2 < p.normals.size()) {
            float* normal = &p.normals[i];
            turned(normal);
            normal[2] /= hang.high;
            normal[0] = normal[0] / hang.wide + hang.drop * outX * normal[2];
            normal[1] = normal[1] / hang.wide + hang.drop * outY * normal[2];
            scaledToOne(normal);
        }
        if (i + 2 < p.tangents.size()) {
            float* tangent = &p.tangents[i];
            turned(tangent);
            tangent[0] *= hang.wide;
            tangent[1] *= hang.wide;
            tangent[2] = tangent[2] * hang.high - hang.drop * (outX * tangent[0] + outY * tangent[1]);
            scaledToOne(tangent);
        }
    }
}

} // namespace

Mesh shapedHedge(Scene& scene, const Mesh& full, const Mesh& simple, HedgeLook look) {
    constexpr std::size_t kMostBushes = 32;
    const std::vector<Bush> bushes = bushesOf(simple);
    const Mesh crown = crownLeaves(scene, full, look == HedgeLook::Bare);
    if (bushes.size() < 2 || bushes.size() > kMostBushes || crown.primitives.empty()) {
        return {};
    }
    Box box;
    for (const auto& p : crown.primitives) {
        for (const std::uint32_t i : p.indices) {
            box.add(&p.positions[std::size_t{i} * 3]);
        }
    }
    const float reach = std::max(box.half(0), box.half(1)), height = box.high[2] - box.low[2];
    if (!(reach > 0) || !(height > 0)) {
        return {};
    }
    const auto colorOf = [&](const Mesh& leaves) { return look == HedgeLook::Autumn ? needlesOf(scene, leaves).color : leafColor(scene, leaves); };
    const auto own = colorOf(crown);
    Mesh out;
    for (std::size_t b = 0; b < bushes.size(); ++b) {
        const Bush& bush = bushes[b];
        const auto color = colorOf(bush.pictures);
        const auto tint = color[1] > 0 && look != HedgeLook::Bare ? leafTint(own, color, 1.08) : std::array<float, 3>{1, 1, 1};
        // Each bush turned its own way, so that they don't look alike.
        const float angle = static_cast<float>(b) * 2.4f, c = std::cos(angle), s = std::sin(angle);
        const auto turn = [&](float* v) {
            const float x = v[0], y = v[1];
            v[0] = x * c - y * s;
            v[1] = x * s + y * c;
        };
        for (Primitive p : crown.primitives) {
            for (std::size_t i = 0; i + 2 < p.positions.size(); i += 3) {
                float* at = &p.positions[i];
                at[0] -= box.middle(0);
                at[1] -= box.middle(1);
                turn(at);
                at[0] = at[0] / reach * bush.box.half(0) + bush.box.middle(0);
                at[1] = at[1] / reach * bush.box.half(1) + bush.box.middle(1);
                at[2] = (at[2] - box.low[2]) / height * (bush.box.high[2] - bush.box.low[2]) + bush.box.low[2];
            }
            for (std::size_t i = 0; i + 2 < p.normals.size(); i += 3) {
                turn(&p.normals[i]);
            }
            for (std::size_t i = 0; i + 2 < p.tangents.size(); i += 3) {
                turn(&p.tangents[i]);
            }
            Material leaves = scene.materials[static_cast<std::size_t>(p.material)];
            for (std::size_t k = 0; k < 3; ++k) {
                leaves.color[k] *= tint[k];
            }
            scene.materials.push_back(std::move(leaves));
            p.material = static_cast<int>(scene.materials.size()) - 1;
            out.primitives.push_back(std::move(p));
        }
    }
    return out;
}

Mesh shapedPine(Scene& scene, const Mesh& full, const Mesh& simple, const SeasonTrees* season) {
    if (!std::ranges::all_of(full.primitives, sound) || (season != nullptr && !std::ranges::all_of(season->full.primitives, sound))) {
        return {};
    }
    const FirParts parts = partsOf(scene, full);
    const Needles from = needlesOf(scene, parts.boughs), to = needlesOf(scene, simple);
    if (!(from.top > 0) || !(from.reach > 0) || !(to.top > 0) || !(to.reach > 0)) {
        return {};
    }
    // Boughs catch more light than the other trees' leaves, so they need less brightening.
    constexpr double kBrightness = 1.02, kMuted = 0.8;
    const double grey = (to.color[0] + to.color[1] + to.color[2]) / 3;
    std::array<double, 3> muted{};
    for (std::size_t k = 0; k < 3; ++k) {
        muted[k] = grey + (to.color[k] - grey) * kMuted;
    }
    // A brown pine's pictures mix brown and green needles and look olive from afar. All in their average
    // colour it would look dead, so it gets an olive green.
    if (to.color[0] > to.color[1]) {
        constexpr double kOliveRed = 0.7;  // of its green
        muted[0] = muted[1] * kOliveRed;
    }
    const std::array<float, 3> needles = season == nullptr ? leafTint(from.color, muted, kBrightness) : std::array<float, 3>{1, 1, 1};

    const FirParts drawn = season != nullptr ? partsLike(parts, season->full) : parts;
    Mesh out;
    const float high = to.top / from.top, wide = to.reach / from.reach;
    for (const auto& p : drawn.boughs.primitives) {
        // A season's bough may have no material that can be read.
        if (p.material < 0 || static_cast<std::size_t>(p.material) >= scene.materials.size()) {
            continue;
        }
        Material own = scene.materials[static_cast<std::size_t>(p.material)];
        for (std::size_t k = 0; k < 3; ++k) {
            own.color[k] *= needles[k];
        }
        scene.materials.push_back(std::move(own));
        // The fir's boughs are level and can't be seen from the side. These hang, one set steeper than
        // the other, and hide the trunk between them.
        for (const Hang& hang : {Hang{high, wide, 0, 0.45f}, Hang{high, wide * 0.9f, 0.6f, 0.95f}}) {
            Primitive part = p;
            part.material = static_cast<int>(scene.materials.size()) - 1;
            hangBoughs(part, hang);
            out.primitives.push_back(std::move(part));
        }
    }
    // The trunk ends just below the highest needles.
    float trunkTop = 0;
    for (const auto& p : drawn.rest.primitives) {
        for (std::size_t i = 2; i < p.positions.size(); i += 3) {
            trunkTop = std::max(trunkTop, p.positions[i]);
        }
    }
    const float trunkHigh = trunkTop > 0 ? to.top * 0.97f / trunkTop : 1.0f;
    for (Primitive p : drawn.rest.primitives) {
        for (float& v : p.positions) {
            v *= trunkHigh;
        }
        out.primitives.push_back(std::move(p));
    }
    return out;
}

Mesh shapedTree(Scene& scene, const Mesh& full, const Mesh& simple, int kind, const SeasonTrees* season) {
    const Crown from = crownOf(scene, full), to = crownOf(scene, simple);
    if (!(from.bottom > 0) || !(to.bottom > 0) || from.bottom >= from.top || to.bottom >= to.top) {
        return {};
    }
    const std::array<float, 3> leaves = leafTint(from.color, to.color, 1.45);
    // Every third kind has browner bark.
    const std::array<float, 3> bark = kind % 3 == 0 ? std::array<float, 3>{0.8f, 0.68f, 0.54f} : std::array<float, 3>{1, 1, 1};
    // A turn that differs from any other kind's, and a twist one way or the other.
    const float turn = static_cast<float>(kind) * 2.4f, twist = kind % 4 < 2 ? 0.6f : -0.6f;
    const bool mirrored = kind % 2 == 0;

    // Tinted by materials of its own, as vertex colours can only darken.
    std::map<int, int> tinted;
    const auto tint = [&](int material, const std::array<float, 3>& color) {
        if (material < 0 || static_cast<std::size_t>(material) >= scene.materials.size()) {
            return material;
        }
        const auto [known, added] = tinted.try_emplace(material, static_cast<int>(scene.materials.size()));
        if (added) {
            Material own = scene.materials[static_cast<std::size_t>(material)];
            for (std::size_t k = 0; k < 3; ++k) {
                own.color[k] *= color[k];
            }
            scene.materials.push_back(std::move(own));
        }
        return known->second;
    };

    Mesh out = season != nullptr ? season->full : full;
    for (auto& p : out.primitives) {
        const std::size_t points = p.positions.size() / 3;
        for (std::size_t i = 0; i < points; ++i) {
            float* at = &p.positions[i * 3];
            const Fit fit = fitAt(from, to, at[2]);
            const float angle = turn + twist * at[2] / from.top, c = std::cos(angle), s = std::sin(angle);
            const auto turned = [&](float* v) {
                const float x = mirrored ? -v[0] : v[0], y = v[1];
                v[0] = x * c - y * s;
                v[1] = x * s + y * c;
            };
            turned(at);
            at[0] *= fit.width;
            at[1] *= fit.width;
            at[2] = fit.height;
            if (p.normals.size() >= (i + 1) * 3) {
                turned(&p.normals[i * 3]);
            }
            if (p.tangents.size() >= (i + 1) * 3) {
                turned(&p.tangents[i * 3]);
            }
        }
        if (mirrored) {
            for (std::size_t t = 0; t + 2 < p.indices.size(); t += 3) {
                std::swap(p.indices[t + 1], p.indices[t + 2]);
            }
        }
        if (season == nullptr) {
            p.material = tint(p.material, p.group == "foliage" ? leaves : bark);
        }
    }
    return out;
}

namespace {

void move(Mesh& mesh, float x, float y) {
    for (auto& p : mesh.primitives) {
        for (std::size_t i = 0; i + 2 < p.positions.size(); i += 3) {
            p.positions[i] += x;
            p.positions[i + 1] += y;
        }
    }
}

// Adds a copy of the same primitive to `joined`, in another place, so that both are one draw.
void join(Primitive& joined, const Primitive& p) {
    const auto first = static_cast<std::uint32_t>(joined.positions.size() / 3);
    for (const auto values : {&Primitive::positions, &Primitive::normals, &Primitive::uvs, &Primitive::alphas, &Primitive::tangents, &Primitive::colors, &Primitive::lightUvs}) {
        (joined.*values).insert((joined.*values).end(), (p.*values).begin(), (p.*values).end());
    }
    for (const std::uint32_t i : p.indices) {
        joined.indices.push_back(first + i);
    }
}

// Whether two tints of one material can't be told apart.
bool sameTint(const Scene& scene, int a, int b) {
    if (a == b) {
        return true;
    }
    const auto count = static_cast<int>(scene.materials.size());
    if (a < 0 || b < 0 || a >= count || b >= count) {
        return false;
    }
    const auto &one = scene.materials[static_cast<std::size_t>(a)].color, &other = scene.materials[static_cast<std::size_t>(b)].color;
    return std::ranges::equal(one, other, [](float x, float y) { return std::abs(x - y) < 0.02f; });
}

} // namespace

Mesh shapedClump(Scene& scene, const Mesh& full, const Mesh& simple, const SeasonTrees* season) {
    constexpr std::size_t kMostTrees = 32;
    if (!std::ranges::all_of(full.primitives, sound) ||
        (season != nullptr && (!std::ranges::all_of(season->full.primitives, sound) || !std::ranges::all_of(season->simple.primitives, sound)))) {
        return {};
    }
    Mesh pictures, out;
    for (const auto& p : simple.primitives) {
        if (isShadow(p)) {
            continue;
        }
        Mesh alone;
        alone.primitives.push_back(p);
        const auto color = leafColor(scene, alone);
        (color[1] > 0 ? pictures : out).primitives.push_back(p);
    }
    if (season != nullptr && !out.primitives.empty()) {
        // The fence as the season shows it.
        out.primitives.clear();
        for (const auto& p : season->simple.primitives) {
            if (!isShadow(p) && p.group.find("fence_") != std::string::npos) {
                out.primitives.push_back(p);
            }
        }
    }
    const std::vector<Bush> trees = bushesOf(pictures);
    if (trees.empty() || trees.size() > kMostTrees) {
        return {};
    }
    struct Joined {
        std::size_t source, at;  // the primitive of `full` and where its copies are in `out`
    };
    std::vector<Joined> joined;
    for (std::size_t t = 0; t < trees.size(); ++t) {
        const float x = trees[t].box.middle(0), y = trees[t].box.middle(1);
        Mesh own = trees[t].pictures;
        move(own, -x, -y);
        Mesh tree = shapedTree(scene, full, own, static_cast<int>(t) + 1, season);
        if (tree.primitives.empty()) {
            return {};
        }
        move(tree, x, y);
        for (std::size_t k = 0; k < tree.primitives.size(); ++k) {
            Primitive& p = tree.primitives[k];
            const auto same = std::ranges::find_if(joined, [&](const Joined& j) { return j.source == k && sameTint(scene, out.primitives[j.at].material, p.material); });
            if (same != joined.end()) {
                join(out.primitives[same->at], p);
            } else {
                joined.push_back({k, out.primitives.size()});
                out.primitives.push_back(std::move(p));
            }
        }
    }
    return out;
}

Mesh softerGreens(Scene& scene, const Mesh& plant, std::map<int, int>& softened) {
    Mesh out = plant;
    for (auto& p : out.primitives) {
        if (p.material < 0 || static_cast<std::size_t>(p.material) >= scene.materials.size()) {
            continue;
        }
        Material material = scene.materials[static_cast<std::size_t>(p.material)];
        if (material.alpha == AlphaMode::Blend || material.image < 0 || static_cast<std::size_t>(material.image) >= scene.images.size()) {
            continue;
        }
        const auto [known, added] = softened.try_emplace(material.image, static_cast<int>(scene.images.size()));
        if (added) {
            const auto soften = [](std::vector<std::uint8_t> pixels) {
                for (std::size_t i = 0; i + 3 < pixels.size(); i += 4) {
                    std::uint8_t* pixel = &pixels[i];
                    if (isLeaf(pixel)) {
                        const auto soft = softGreen({static_cast<double>(pixel[0]), static_cast<double>(pixel[1]), static_cast<double>(pixel[2])});
                        for (std::size_t k = 0; k < 3; ++k) {
                            pixel[k] = static_cast<std::uint8_t>(std::clamp(std::lround(soft[k]), 0l, 255l));
                        }
                    }
                }
                return pixels;
            };
            const Image& given = scene.images[static_cast<std::size_t>(material.image)];
            Image image;
            image.width = given.width;
            image.height = given.height;
            image.rgba = soften(pixelsOf(given));
            for (std::size_t level = 1; given.rgba.empty() && level < given.blockLevels.size(); ++level) {
                const std::uint32_t width = std::max(given.width >> level, 1u), height = std::max(given.height >> level, 1u);
                if (given.blockLevels[level].size() < scenegraph::textureBytes(width, height, given.blockFormat)) {
                    image.smallerLevels.clear();
                    break;
                }
                image.smallerLevels.push_back(soften(scenegraph::decodeRgba(given.blockLevels[level], width, height, given.blockFormat)));
            }
            for (const auto& level : given.smallerLevels) {
                image.smallerLevels.push_back(soften(level));
            }
            scene.images.push_back(std::move(image));
        }
        material.image = known->second;
        scene.materials.push_back(std::move(material));
        p.material = static_cast<int>(scene.materials.size()) - 1;
    }
    return out;
}

Mesh variedTree(Scene& scene, const Mesh& tree, std::size_t look) {
    struct Look {
        float width, height;
        std::array<float, 3> tint;
    };
    constexpr std::array<Look, kTreeLooks> kLooks{{{1, 1, {1, 1, 1}},
                                                   {1.08f, 0.92f, {1.08f, 1, 0.92f}},
                                                   {0.94f, 1.1f, {0.9f, 0.93f, 0.88f}},
                                                   {1.12f, 1.04f, {0.98f, 1.03f, 1}},
                                                   {0.92f, 0.86f, {1.06f, 0.96f, 0.9f}},
                                                   {1.04f, 1.16f, {1.05f, 1.05f, 1}},
                                                   {0.98f, 0.96f, {0.84f, 0.87f, 0.8f}},
                                                   {1.14f, 1.08f, {0.94f, 0.98f, 0.9f}}}};
    constexpr float kLean = 0.035f;  // sideways for each unit up
    Mesh out = tree;
    if (look % kTreeLooks == 0) {
        return out;
    }
    const Look& own = kLooks[look % kTreeLooks];
    const bool mirrored = look % 2 == 1;
    const float angle = static_cast<float>(look) * 2.4f, c = std::cos(angle), s = std::sin(angle);
    const float leanX = kLean * std::cos(angle * 1.7f), leanY = kLean * std::sin(angle * 1.7f);
    const auto turn = [&](float* v) {
        const float x = mirrored ? -v[0] : v[0], y = v[1];
        v[0] = x * c - y * s;
        v[1] = x * s + y * c;
    };
    const auto flip = [](std::vector<std::uint32_t>& indices) {
        for (std::size_t t = 0; t + 2 < indices.size(); t += 3) {
            std::swap(indices[t + 1], indices[t + 2]);
        }
    };
    std::map<int, int> tinted;
    for (auto& p : out.primitives) {
        for (std::size_t i = 0; i + 2 < p.positions.size(); i += 3) {
            float* at = &p.positions[i];
            turn(at);
            at[2] *= own.height;
            at[0] = at[0] * own.width + at[2] * leanX;
            at[1] = at[1] * own.width + at[2] * leanY;
        }
        for (auto* directions : {&p.normals, &p.tangents}) {
            for (std::size_t i = 0; i + 2 < directions->size(); i += 3) {
                turn(&(*directions)[i]);
            }
        }
        if (mirrored) {
            flip(p.indices);
            for (auto& lighter : p.lighter) {
                flip(lighter.indices);
            }
        }
        if (isShadow(p) || p.material < 0 || static_cast<std::size_t>(p.material) >= scene.materials.size()) {
            continue;
        }
        const auto [known, added] = tinted.try_emplace(p.material, static_cast<int>(scene.materials.size()));
        if (added) {
            Material material = scene.materials[static_cast<std::size_t>(p.material)];
            for (std::size_t k = 0; k < 3; ++k) {
                material.color[k] *= own.tint[k];
            }
            scene.materials.push_back(std::move(material));
        }
        p.material = known->second;
    }
    return out;
}

}  // namespace ts2::scene
