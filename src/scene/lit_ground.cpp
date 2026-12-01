#include "scene/lit_ground.hpp"

#include "scene/lot_parts.hpp"
#include "scene/scene.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>

namespace ts2::scene::litground {

namespace {

constexpr int kLightTexelsPerTile = 8;  // the floor light maps'
constexpr int kStep = kLightTexelsPerTile / LitGround::kPerTile;
// Light maps past this size (never from a lot) are left out.
constexpr int kMaxTexels = 1024;
// How far around the room's light averages floors and walls, in tiles (see LitGround::average).
constexpr float kAverageTiles = 3;

std::atomic<bool> bounceOn{false};

// The light at a light map's texel (they hold half of it).
Color lightAt(const Image& image, int x, int y) {
    const std::size_t i = (static_cast<std::size_t>(y) * image.width + static_cast<std::size_t>(x)) * 4;
    return {image.rgba[i] * 2 / 255.0f, image.rgba[i + 1] * 2 / 255.0f, image.rgba[i + 2] * 2 / 255.0f};
}

// Blurs the light of one storey's texels along x, then y, over a tile each way. Texels without floor
// (in `floors`) neither take nor give light, and texels of different rooms (in `rooms`) none to
// each other, so a room's floor doesn't light the next room's through their wall.
void blur(std::vector<std::array<float, 4>>& texels, const std::vector<std::array<float, 4>>& floors, const std::vector<int>& rooms, std::size_t first, int width,
          int height) {
    static constexpr float kWeights[5] = {1, 4, 6, 4, 1};
    std::vector<std::array<float, 4>> pass(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    for (int along = 0; along < 2; ++along) {
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const std::size_t at = first + static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x);
                auto& out = pass[at - first];
                out = texels[at];
                if (floors[at][3] <= LitGround::kNone) {
                    continue;
                }
                float sum[3] = {0, 0, 0}, weight = 0;
                for (int k = -2; k <= 2; ++k) {
                    const int sx = along == 0 ? x + k : x, sy = along == 0 ? y : y + k;
                    if (sx < 0 || sy < 0 || sx >= width || sy >= height) {
                        continue;
                    }
                    const std::size_t from = first + static_cast<std::size_t>(sy) * static_cast<std::size_t>(width) + static_cast<std::size_t>(sx);
                    const auto& s = texels[from];
                    if (floors[from][3] <= LitGround::kNone || rooms[from] != rooms[at]) {
                        continue;
                    }
                    for (int c = 0; c < 3; ++c) {
                        sum[c] += s[c] * kWeights[k + 2];
                    }
                    weight += kWeights[k + 2];
                }
                for (int c = 0; c < 3; ++c) {
                    out[c] = sum[c] / weight;
                }
            }
        }
        std::copy(pass.begin(), pass.end(), texels.begin() + static_cast<std::ptrdiff_t>(first));
    }
}

// The light each straight wall's faces send, into out.walls (see LitGround::walls).
void addWalls(LitGround& out, const Scene& scene, const Inputs& in) {
    const auto& maps = *scene.lightMaps;
    if (!scene.lotWalls || !in.wallColor || maps.walls < 0 || static_cast<std::size_t>(maps.walls) >= scene.images.size()) {
        return;
    }
    const Image& atlas = scene.images[static_cast<std::size_t>(maps.walls)];
    if (atlas.rgba.size() != static_cast<std::size_t>(atlas.width) * atlas.height * 4) {
        return;
    }
    const int across = out.width / LitGround::kPerTile + 1, along = out.height / LitGround::kPerTile + 1;
    const std::size_t perLevel = static_cast<std::size_t>(across) * static_cast<std::size_t>(along) * 2;
    out.walls.assign(perLevel * static_cast<std::size_t>(out.levels) * LitGround::kWallTexels, {0, 0, 0, 0});
    for (const ThickWall& w : scene.lotWalls->walls) {
        if (w.clear) {
            continue;  // lets the light through
        }
        const int x0 = static_cast<int>(std::lround(w.q.x0)), y0 = static_cast<int>(std::lround(w.q.y0));
        const int x1 = static_cast<int>(std::lround(w.q.x1)), y1 = static_cast<int>(std::lround(w.q.y1));
        const int level = w.level - in.groundGridLevel;
        const bool alongX = y0 == y1 && std::abs(x1 - x0) == 1, alongY = x0 == x1 && std::abs(y1 - y0) == 1;
        // Diagonal walls are left out.
        if (level < 0 || level >= out.levels || (!alongX && !alongY)) {
            continue;
        }
        const int x = std::min(x0, x1), y = std::min(y0, y1);
        if (x < 0 || y < 0 || x >= across || y >= along) {
            continue;
        }
        const std::size_t at = (static_cast<std::size_t>(level) * perLevel + (alongX ? 0 : perLevel / 2) +
                                static_cast<std::size_t>(y) * static_cast<std::size_t>(across) + static_cast<std::size_t>(x)) * LitGround::kWallTexels;
        out.walls[at] = {std::min(w.q.bottom0, w.q.bottom1), std::max(w.q.top0, w.q.top1), 1, 0};
        for (const bool left : {true, false}) {
            // A face walked from its first point to its second looks to its right.
            const std::array<int, 5> key = left ? std::array<int, 5>{level, x0, y0, x1, y1} : std::array<int, 5>{level, x1, y1, x0, y0};
            const auto rect = maps.wallRects.find(key);
            const auto color = in.wallColor(left ? w.leftCovering : w.rightCovering);
            if (rect == maps.wallRects.end() || !color) {
                continue;
            }
            const auto& r = rect->second;
            if (r.x0 < 0 || r.y0 < 0 || r.x1 > static_cast<int>(atlas.width) || r.y1 > static_cast<int>(atlas.height) || r.x1 <= r.x0 || r.y1 <= r.y0) {
                continue;
            }
            Color light{0, 0, 0};
            for (int ty = r.y0; ty < r.y1; ++ty) {
                for (int tx = r.x0; tx < r.x1; ++tx) {
                    const Color l = lightAt(atlas, tx, ty);
                    for (int c = 0; c < 3; ++c) {
                        light[c] += l[c];
                    }
                }
            }
            const float texels = static_cast<float>((r.x1 - r.x0) * (r.y1 - r.y0));
            const int faceX = key[4] - key[2], faceY = -(key[3] - key[1]);  // the way it looks
            auto& sent = out.walls[at + ((alongX ? faceY : faceX) > 0 ? 1 : 2)];
            sent = {(*color)[0] * light[0] / texels, (*color)[1] * light[1] / texels, (*color)[2] * light[2] / texels, (left ? w.roomLeft : w.roomRight) ? 1.0f : 0.0f};
        }
    }
    // A face looking into a room sends only how much it differs from the faces around it, as the
    // room's light already spreads their average over the room. A dark wall among light ones then
    // takes light away.
    struct Face {
        float x, y;
        int level;
        std::size_t at;
    };
    std::vector<Face> faces;
    for (int level = 0; level < out.levels; ++level) {
        for (int side = 0; side < 2; ++side) {
            for (int y = 0; y < along; ++y) {
                for (int x = 0; x < across; ++x) {
                    const std::size_t at = (static_cast<std::size_t>(level) * perLevel + (side ? perLevel / 2 : 0) + static_cast<std::size_t>(y) * static_cast<std::size_t>(across) +
                                            static_cast<std::size_t>(x)) * LitGround::kWallTexels;
                    for (std::size_t slot = 1; slot < 3; ++slot) {
                        if (out.walls[at][2] > 0.5f && out.walls[at + slot][3] > 0.5f) {
                            faces.push_back({side == 0 ? x + 0.5f : static_cast<float>(x), side == 0 ? static_cast<float>(y) : y + 0.5f, level, at + slot});
                        }
                    }
                }
            }
        }
    }
    std::vector<std::array<float, 3>> differences(faces.size(), {0, 0, 0});
    for (std::size_t i = 0; i < faces.size(); ++i) {
        Color sum{0, 0, 0};
        int count = 0;
        for (const Face& other : faces) {
            const float dx = other.x - faces[i].x, dy = other.y - faces[i].y;
            if (other.level != faces[i].level || dx * dx + dy * dy > kAverageTiles * kAverageTiles) continue;
            for (std::size_t c = 0; c < 3; ++c) sum[c] += out.walls[other.at][c];
            ++count;
        }
        for (std::size_t c = 0; c < 3; ++c) differences[i][c] = out.walls[faces[i].at][c] - sum[c] / static_cast<float>(count);
    }
    for (std::size_t i = 0; i < faces.size(); ++i) {
        for (std::size_t c = 0; c < 3; ++c) out.walls[faces[i].at][c] = differences[i][c];
    }
}

// Blurs one storey's rgb over `radius` texels each way, twice along x and y, texels without floor
// (in `floors`) neither taking nor giving, and only within each room (in `rooms`).
void blurWide(std::vector<std::array<float, 4>>& values, const std::vector<std::array<float, 4>>& floors, const std::vector<int>& rooms, std::size_t first, int width,
              int height, int radius) {
    std::vector<std::array<float, 4>> pass(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    for (int round = 0; round < 4; ++round) {
        const bool alongX = round % 2 == 0;
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const std::size_t at = first + static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x);
                auto& out = pass[at - first];
                out = values[at];
                if (floors[at][3] <= LitGround::kNone) continue;
                float sum[3] = {0, 0, 0}, weight = 0;
                for (int k = -radius; k <= radius; ++k) {
                    const int sx = alongX ? x + k : x, sy = alongX ? y : y + k;
                    if (sx < 0 || sy < 0 || sx >= width || sy >= height) continue;
                    const std::size_t from = first + static_cast<std::size_t>(sy) * static_cast<std::size_t>(width) + static_cast<std::size_t>(sx);
                    if (floors[from][3] <= LitGround::kNone || rooms[from] != rooms[at]) continue;
                    for (std::size_t c = 0; c < 3; ++c) sum[c] += values[from][c];
                    weight += 1;
                }
                for (std::size_t c = 0; c < 3; ++c) out[c] = sum[c] / weight;
            }
        }
        std::copy(pass.begin(), pass.end(), values.begin() + static_cast<std::ptrdiff_t>(first));
    }
}

} // namespace

LitGround build(const Scene& scene, const Inputs& in) {
    LitGround out;
    out.strength = in.strength;
    if (!scene.lightMaps || !in.floorColor || !in.corner) {
        return out;
    }
    const auto& maps = *scene.lightMaps;
    std::vector<const Image*> storeys;
    for (std::size_t m = 0; m < maps.floors.size(); ++m) {
        const int index = maps.floors[m];
        if (maps.lowest + static_cast<int>(m) < 0) {
            continue;  // a pool's storey below the ground
        }
        if (index < 0 || static_cast<std::size_t>(index) >= scene.images.size()) {
            break;
        }
        const Image& image = scene.images[static_cast<std::size_t>(index)];
        if (image.width == 0 || image.width > kMaxTexels || image.height > kMaxTexels || image.rgba.size() != static_cast<std::size_t>(image.width) * image.height * 4 ||
            (!storeys.empty() && (image.width != storeys[0]->width || image.height != storeys[0]->height))) {
            break;
        }
        storeys.push_back(&image);
    }
    if (storeys.empty()) {
        return out;
    }
    out.width = static_cast<int>(storeys[0]->width) / kStep;
    out.height = static_cast<int>(storeys[0]->height) / kStep;
    out.levels = static_cast<int>(storeys.size());
    out.texels.assign(static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height) * storeys.size(), {0, 0, 0, LitGround::kNone});
    out.rest.assign(out.texels.size(), {0, 0, 0, 0});
    out.average.assign(out.texels.size(), {0, 0, 0, 0});
    // Each texel's room, from the quarter along its tile's side in x (0 outdoors).
    std::vector<int> rooms(out.texels.size(), 0);
    for (int level = 0; level < out.levels; ++level) {
        const Image& image = *storeys[static_cast<std::size_t>(level)];
        const std::size_t first = static_cast<std::size_t>(level) * static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height);
        for (int v = 0; v < out.height; ++v) {
            for (int u = 0; u < out.width; ++u) {
                const int tx = u / LitGround::kPerTile, ty = v / LitGround::kPerTile;
                // A texel covers a corner of its tile, between the two quarters along that tile's sides.
                const bool highX = u % LitGround::kPerTile != 0, highY = v % LitGround::kPerTile != 0;
                const auto a = in.floorColor(level, tx, ty, highX ? 2 : 0), b = in.floorColor(level, tx, ty, highY ? 1 : 3);
                if (!a && !b) {
                    continue;
                }
                Color color{};
                for (int c = 0; c < 3; ++c) {
                    color[c] = a && b ? ((*a)[c] + (*b)[c]) / 2 : (a ? *a : *b)[c];
                }
                Color light{0, 0, 0};
                float sun = 0;  // how much of the sun reaches, 0 to 1
                for (int y = v * kStep; y < (v + 1) * kStep; ++y) {
                    for (int x = u * kStep; x < (u + 1) * kStep; ++x) {
                        const Color l = lightAt(image, x, y);
                        for (int c = 0; c < 3; ++c) {
                            light[c] += l[c] / (kStep * kStep);
                        }
                        // The alpha holds the square root of it.
                        const float alpha = image.rgba[(static_cast<std::size_t>(y) * image.width + static_cast<std::size_t>(x)) * 4 + 3] / 255.0f;
                        sun += alpha * alpha / (kStep * kStep);
                    }
                }
                const bool outside = in.outdoors && (in.outdoors(level, tx, ty, highX ? 2 : 0) || in.outdoors(level, tx, ty, highY ? 1 : 3));
                rooms[first + static_cast<std::size_t>(v) * static_cast<std::size_t>(out.width) + static_cast<std::size_t>(u)] =
                    outside || !in.room ? 0 : in.room(level, tx, ty, highX ? 2 : 0);
                Color sunLight{0, 0, 0};
                for (int c = 0; c < 3; ++c) {
                    sunLight[c] = outside ? std::min(in.sunOnFlat[c] * sun, light[c]) : 0.0f;
                }
                // The floor's height at the texel's middle, between its tile's corners.
                const float fx = (u % LitGround::kPerTile + 0.5f) / LitGround::kPerTile, fy = (v % LitGround::kPerTile + 0.5f) / LitGround::kPerTile;
                const float low = in.corner(level, tx, ty) * (1 - fx) + in.corner(level, tx + 1, ty) * fx;
                const float high = in.corner(level, tx, ty + 1) * (1 - fx) + in.corner(level, tx + 1, ty + 1) * fx;
                const std::size_t at = first + static_cast<std::size_t>(v) * static_cast<std::size_t>(out.width) + static_cast<std::size_t>(u);
                out.texels[at] = {color[0] * sunLight[0], color[1] * sunLight[1], color[2] * sunLight[2], low * (1 - fy) + high * fy};
                out.rest[at] = {color[0] * (light[0] - sunLight[0]), color[1] * (light[1] - sunLight[1]), color[2] * (light[2] - sunLight[2]),
                                static_cast<float>(outside || !in.room ? 0 : in.room(level, tx, ty, highX ? 2 : 0))};
                // What the room's light makes of it: the covering's colour with only roomSaturation of
                // its difference from white kept, as the room's samples take it.
                for (std::size_t c = 0; c < 3; ++c) {
                    const float seen = outside ? color[c] : 1 + (color[c] - 1) * in.roomSaturation;
                    out.average[at][c] = seen * (sunLight[c] + (light[c] - sunLight[c]) * LitGround::kRestSent);
                }
                out.average[at][3] = outside ? 0.0f : 1.0f;
            }
        }
        blur(out.rest, out.texels, rooms, first, out.width, out.height);
        blur(out.texels, out.texels, rooms, first, out.width, out.height);
        blurWide(out.average, out.texels, rooms, first, out.width, out.height, static_cast<int>(kAverageTiles * LitGround::kPerTile));
    }
    addWalls(out, scene, in);
    return out;
}

Color averageAt(const LitGround& lit, float x, float y, float z) {
    const int u = static_cast<int>(std::floor(x * LitGround::kPerTile)), v = static_cast<int>(std::floor(y * LitGround::kPerTile));
    if (u < 0 || v < 0 || u >= lit.width || v >= lit.height || lit.average.size() != lit.texels.size()) {
        return {0, 0, 0};
    }
    for (int level = lit.levels - 1; level >= 0; --level) {
        const std::size_t i = (static_cast<std::size_t>(level) * static_cast<std::size_t>(lit.height) + static_cast<std::size_t>(v)) * static_cast<std::size_t>(lit.width) +
                              static_cast<std::size_t>(u);
        if (lit.texels[i][3] > LitGround::kNone && lit.texels[i][3] <= z + 0.05f) {
            return {lit.average[i][0], lit.average[i][1], lit.average[i][2]};
        }
    }
    return {0, 0, 0};
}

bool indoorAt(const LitGround& lit, float x, float y, float z) {
    const int u = static_cast<int>(std::floor(x * LitGround::kPerTile)), v = static_cast<int>(std::floor(y * LitGround::kPerTile));
    if (u < 0 || v < 0 || u >= lit.width || v >= lit.height || lit.average.size() != lit.texels.size()) {
        return false;
    }
    for (int level = lit.levels - 1; level >= 0; --level) {
        const std::size_t i = (static_cast<std::size_t>(level) * static_cast<std::size_t>(lit.height) + static_cast<std::size_t>(v)) * static_cast<std::size_t>(lit.width) +
                              static_cast<std::size_t>(u);
        if (lit.texels[i][3] > LitGround::kNone && lit.texels[i][3] <= z + 0.05f) {
            return lit.average[i][3] > 0.5f;
        }
    }
    return false;
}

void setOn(bool on) {
    bounceOn = on;
}

bool on() {
    return bounceOn;
}

} // namespace ts2::scene::litground
